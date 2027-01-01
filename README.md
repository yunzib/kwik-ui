<div align="center">
<h1>kwik-ui(c++ 声明式UI库)</h1>
<p>简体中文 | <a href="README.en.md">English</a></p>
</div>

<p align="center">
<img alt="" src="https://img.shields.io/badge/release-v0.6.58-brightgreen" style="display: inline-block;" />
<img alt="" src="https://img.shields.io/badge/c%2B%2B-26%20%7C%2017-brightgreen" style="display: inline-block;" />
<img alt="" src="https://img.shields.io/badge/js engine-quickjs ng-brightgreen" style="display: inline-block;" />
</p>

# 1. 项目描述
- 基于 C++26 Modules、QuickJS 与 Vulkan 的声明式跨平台 UI 框架。Vulkan GPU 硬件加速渲染，QuickJS 驱动 JS 声明组件树，实现高性能、低延迟的原生 UI 体验。低开销 C++ 内核 + 灵活 JS 逻辑，适用于嵌入式 Linux 及跨平台应用开发。
- **同仓双构建**：一份源两种交付——cxx26 主线（GCC16 模块 + P2996 反射）；cxx17 兼容线（`packages_gen17/` 入仓快照，经典头/TU，零模块零转译零 Python，面向 C++17 工具链 / Android NDK）。详见 [docs/双模式构建与集成指南.md](docs/双模式构建与集成指南.md)。
- **文档导航**：完整目录（使用者 / 平台开发指南 / 集成 / 开发发布）见 [docs/README.md](docs/README.md)；平台与后端组合唯一总表见 [docs/平台与后端支持矩阵.md](docs/平台与后端支持矩阵.md)，Windows 开发见 [docs/Windows 开发指南.md](docs/Windows%20开发指南.md)。
- **Android 支持**：`KwikActivity` 薄壳（NativeActivity 子类：窗口 surface 交还框架绘制 + 全屏 SurfaceView 交给 native 渲染）与 `KwikImeBridge`（系统 IME/insets/返回）随 `classes.dex` 打包，业务仍全在 C++/JS；系统 Vulkan 渲染，cxx17 快照线交叉构建（arm64-v8a），JS 字节码嵌入单个 `libkwik-android.so`。模板 [examples/external-android](examples/external-android/)，完整手册 [docs/Android开发指南.md](docs/Android开发指南.md)。
- **HarmonyOS 支持**：ArkTS 薄壳（`XComponent` surface，约 40 行）+ native napi 模块 `libentry.so` 自绘，Vulkan 经 `VK_OHOS_surface` / `vkCreateSurfaceOHOS` 上屏，cxx17 快照线交叉构建（arm64-v8a），JS 字节码嵌入 so；HAP 由 hvigor CLI 打包、`hap-sign-tool` 签名（无需 DevEco Studio）。模板 [examples/external-harmony](examples/external-harmony/)，完整手册 [docs/HarmonyOS开发指南.md](docs/HarmonyOS开发指南.md)。
- **Linux Wayland 支持**：原生 Wayland 窗口后端（`KWIK_PLATFORM_BACKEND=wayland`）——自建 Wayland 窗口 + libdecor-0，支持 Vulkan 与 Desktop OpenGL 3.3 Core 两套渲染后端（含 IME/剪贴板/分数缩放/客户端光标）。完整环境/编译/运行说明见 [docs/Linux Wayland 开发指南.md](docs/Linux%20Wayland%20开发指南.md)。
- **Linux X11 支持**：原生 Xlib 窗口后端（`KWIK_PLATFORM_BACKEND=x11`）——XIM 中文输入、CLIPBOARD 剪贴板、EWMH 窗口控制与无边框拖拽区；渲染接通 Vulkan `VK_KHR_xlib_surface` 与 Desktop OpenGL 3.3 Core（X11 EGL）。完整环境/编译/运行说明见 [docs/X11开发指南.md](docs/X11开发指南.md)。
- **Linux ARM 支持**：Buildroot 根文件系统上 Weston 合成器（Wayland 客户端：Vulkan/PanVK 与嵌入式 OpenGL ES 3.0 两套示例）与 DRM/KMS 裸屏直出（Vulkan surfaceless 与 GLES/GBM 两套示例，dma-buf 零拷贝页翻转 + evdev 触摸/键盘）；cxx17 快照线 aarch64 交叉构建，SDK 一次编译、示例独立消费。示例 [examples/external-linux-arm](examples/external-linux-arm/)（Weston Vulkan）、[examples/external-linux-arm-gles](examples/external-linux-arm-gles/)（Weston GLES 3.0）、[examples/external-linux-arm-drm](examples/external-linux-arm-drm/)（DRM Vulkan）与 [examples/external-linux-arm-drm-gles](examples/external-linux-arm-drm-gles/)（DRM GLES 3.0），手册 [docs/linux-arm/Linux ARM 开发指南.md](docs/linux-arm/Linux%20ARM%20开发指南.md)。
- 支持Debug和Release模式， 通过enableHotReload 配置启用
    - Debug： 支持ui文件热重载，实时预览
    - Release: ui文件直接编译为字节码嵌入可执行程序，单可执行程序发布，无运行时文件解析, 性能和原生C++持平。

# 2. 开发环境
- IDE: VSCODE
    - 插件： clangd, CMake Tools, CodeAtlas C++
- 操作系统： Windows11
- 编译器（多工具链支持）：
    - GCC 16.2.0：cxx26 主线（Windows niXman x86_64-16.2.0-release-posix-seh-ucrt-rt_v14-rev1 / Linux GCC 16.2），也支持 cxx17 兼容线
    - Clang 23（llvm-mingw，libc++）：cxx17 兼容线
    - 交叉工具链：Android NDK r27c（Clang）、HarmonyOS NDK（Clang）、Linux ARM aarch64 Buildroot 工具链
- 构建系统： cmake 4.3.2
- 构建工具： ninja 1.13.2

# 3. 项目效果展示
## 3.1 代码示例

默认示例 [`test/ui/showcase.js`](test/ui/showcase.js) 的核心骨架——主题 token、State 响应式、Flex 布局、卡片选中与 `ref` 双向绑定。完整实现运行 `./example.exe showcase` 查看：

```js
import { Root, Flex, Text, Button, Switch, State, ThemeProvider, theme, ref } from 'kwikui';

// 亮 / 暗两套主题：组件颜色写 @token，ThemeProvider 切换时原位重解析
const light = theme({
    colors: { primary: '#1F2937', onPrimary: '#FFFFFF', surface: '#FFFFFF', onSurface: '#1F2937',
              surfaceVariant: '#F8F5F0', onSurfaceVariant: '#7A746C', outline: '#EAE4DC' },
    shape: { borderRadius: 12 },
});
const dark = theme({
    mode: 'dark',
    colors: { primary: '#F3F4F6', onPrimary: '#17181C', surface: '#1D1D25', onSurface: '#F3F4F6',
              surfaceVariant: '#141419', onSurfaceVariant: '#9B9BA7', outline: '#2D2D38' },
    shape: { borderRadius: 12 },
});

const ui = new State({ dark: false, selected: 0, autoScan: true });
const devices = [
    { name: '装配机械臂', cat: '控制器', tint: '#F3D9D5' },
    { name: '温室环境站', cat: '传感器', tint: '#F6E7C7' },
    { name: '洁净室空调', cat: '控制器', tint: '#D8EAE4' },
];

export default () => Root(ThemeProvider({ theme: ui.dark ? dark : light },
    Flex({ direction: 'row', width: 1280, height: 800, padding: 16, gap: 16, background: '@surfaceVariant' }, [
        Flex({ direction: 'column', flexGrow: 1, padding: 10, gap: 16 }, [
            Text({ text: '让设备运行，一目了然。', fontSize: 46, fontWeight: 'bold', color: '@onSurface' }),
            Flex({ direction: 'row', flexWrap: 'wrap', gap: 14 }, [
                ...devices.map((d, i) => Flex({
                    direction: 'column', justifyContent: 'space-between',
                    width: 360, height: 190, padding: 20, borderRadius: 24,
                    background: d.tint, cursor: 'pointer',
                    borderWidth: i === ui.selected ? 2 : 0, borderColor: '@onSurface',
                    onClick: () => { ui.selected = i; },
                }, [
                    Text({ text: d.cat, fontSize: 13, color: '@onSurface' }),
                    Text({ text: d.name, fontSize: 23, fontWeight: 'semibold', color: '@onSurface' }),
                ])),
            ]),
        ]),
        Flex({ direction: 'column', width: 340, padding: 20, gap: 12, borderRadius: 24,
               background: '@surface', borderWidth: 1, borderColor: '@outline' }, [
            Button({ text: ui.dark ? '浅色模式' : '深色模式', height: 32, borderRadius: 16,
                     background: '@surface', color: '@onSurface', borderWidth: 1, borderColor: '@outline',
                     onClick: () => { ui.dark = !ui.dark; } }),
            Text({ text: devices[ui.selected].name, fontSize: 24, fontWeight: 'bold', color: '@onSurface' }),
            Switch({ checked: ref(ui, 'autoScan'), thumbColor: '@onPrimary' }),
        ]),
    ])));
```

完整示例（含筛选胶囊、自绘图标、7 日柱状图与自动巡检）见 [`test/ui/showcase.js`](test/ui/showcase.js)。

## 3.2 效果示例

**KwiK Studio — `./example.exe showcase`**：亮 / 暗主题实时切换、State 筛选与选中、粉彩卡片布局与声明式自绘图标（源码 [`test/ui/showcase.js`](test/ui/showcase.js)）。

<table>
  <tr>
    <td><img src="docs/image/showcase-light.png" alt="KwiK Studio 亮色主题" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td width="50%"><img src="docs/image/showcase-dark.png" alt="KwiK Studio 深色主题" width="100%"></td>
    <td width="50%"><img src="docs/image/car.png" alt="车载 HMI 示例" width="100%"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/image/dataplane.png" alt="四通道数据面（Chart / Table / LazyList / Channel）" width="100%"></td>
    <td width="50%"><img src="docs/image/docsite.png" alt="交互式文档站" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td><img src="docs/image/kwik-trend-test.png" alt="KwiK Trend 四通道示波器示例（Trend 多系列 + 应用层双 X/Y 测量光标）" width="100%"></td>
  </tr>
</table>

- 新增串口助手示例，地址： [https://gitcode.com/metarealm/kwik-serial](https://gitcode.com/metarealm/kwik-serial)
<table>
  <tr>
    <td><img src="docs/image/serial.png" alt="串口助手示例" width="100%"></td>
  </tr>
</table>

- Android 真机示例（微信风格，NativeActivity + JS 字节码嵌入）：
<table>
  <tr>
    <td><img src="docs/image/android-demo-wechat.gif" alt="Android 微信风格示例" width="40%"></td>
  </tr>
</table>

- HarmonyOS 真机示例（微信风格，ArkTS 薄壳 + XComponent + JS 字节码嵌入）：
<table>
  <tr>
    <td><img src="docs/image/harmony-demo-wechat.gif" alt="HarmonyOS 微信风格示例" width="40%"></td>
  </tr>
</table>

- 更多示例可参考：`test/ui/` 与 [docs/0. 快速上手.md](docs/0.%20快速上手.md)
- 组件属性与用法参考：[docs/1.kwik-ui 组件.md](docs/1.kwik-ui%20组件.md)
- 文档站源码：`test/docsite/`

## 3.3 Channel 通信示例

Channel 提供 JS 与 C++ 之间的双向通信，支持单向通知和请求-响应两种模式（详见 [docs/4. Channel.md](docs/4.%20Channel.md)）。Channel 只承载命令/事件（同 topic 同帧合并只保留最后一条），不传逐样本或大块数据；趋势/表格/列表树走 Native Source（见 [docs/9. 数据面.md](docs/9.%20数据面.md)）。

**JS 端：**
```js
import { channel } from 'kwikui';

// ① 通知 C++（发后即忘，无返回值）
channel.send('button_click', { id: Date.now() });

// ② 接收 C++ 通知
channel.on('sensor:temp', function(data) {
    console.log('温度传感器:', data);
});

// ③ 调用 C++ handler（返回 Promise）
const result = await channel.call('get_config', { key: 'theme' });
console.log('配置:', result);  // "dark_theme"
```
**C++ 端（examples/example.cpp）：**
```c++
// 发送通知到 JS（线程安全）
Channel::send("sensor:temp", "temp:25.3,humidity:68.5");

// ── ① 通知: JS → C++ ──
Channel::on("button_click",
            [](const Channel::Data &d) { Log::info("[通知] JS → C++ send 'button_click': {}", d.asString()); });

// ── ② 同步调用 ──
Channel::handle("get_config", [](const Channel::Data &d) -> Channel::Data {
    Log::info("[同步] JS → C++ call 'get_config': {}", d.asString());
    return Channel::Data("dark_theme");
});

// ── ③ 异步线程调用 ──
Channel::handle("start_download", [](const Channel::Data &d, auto respond) {
    Log::info("[异步线程] JS → C++ call 'start_download': {}", d.asString());
    std::thread([d, respond] {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        Channel::getMainThreadQueue().post(
            [respond, result = std::string(d.asString())] { respond(Channel::Data("Downloaded: " + result)); });
    }).detach();
});

// ── ④ 异步协程调用 ──
Channel::handle("process_file", [](const Channel::Data &d) -> Channel::CoroTask {
    Log::info("[协程] JS → C++ call 'process_file': {}", d.asString());
    Channel::Data dataCopy = d;    // ← 在 co_await 之前复制，协程帧拥有此副本
    co_await Channel::thread_pool();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    std::string content = "Processed: " + std::string(dataCopy.asString());
    co_await Channel::main_thread();
    co_return Channel::Data(content);
});
```

# 4. 运行和安装
## 4.1 前置依赖

| 依赖 | 最低版本 |
|---|---|
| CMake | 4.3.2 |
| Ninja | 1.13 |
| 编译器 | GCC 16.2（niXman x86_64-16.2.0-release-posix-seh-ucrt-rt_v14-rev1）；**Clang 23（llvm-mingw，libc++）支持 cxx17 快照线**（`KWIK_BUILD_STD=cxx17`，三方 simdjson 需补丁已随仓登记）——cxx26 模块线等 Clang 反射支持后恢复 |
| Vulkan SDK | 1.3 (可选，找不到则创建 stub target) |

## 4.2 工程编译
工具链路径已固化在 `CMakePresets.json`（gcc 主链 Debug/Release 两档 + clang cxx17 交叉验证档）。
本仓为**单配置生成器**（Ninja）：编译档在 configure 阶段定死到构建树缓存，
`cmake --build` 时无需（也无法）再传 `--config`——档位跟树走，按档分树互不踩
（`build`=Debug、`build-release`=Release）：
```
cmake --preset gcc                  # configure Debug 树（KWIK_BUILD_TYPE 默认 Debug）
cmake --build build -j              # 构建 Debug
cmake --preset gcc-release          # configure Release 树（等价 -DKWIK_BUILD_TYPE=Release）
cmake --build build-release -j      # 构建 Release
```
`KWIK_BUILD_TYPE` 为编译档总入口（Debug / Release / MinSizeRel；`CMAKE_BUILD_TYPE`
被其 FORCE 绑定，直传无效）。

**cxx17 兼容构建**（同编译档语义，另立构建树）：
```
cmake -B build-cxx17 -G Ninja -DKWIK_BUILD_STD=cxx17   # 消费 packages_gen17/ 入仓快照
cmake --build build-cxx17 -j
ctest --test-dir build-cxx17                            # 8/8（含 golden/perf；与 cxx26 同口径）
```
配置期默认执行快照新鲜度校验（漂移即 FATAL 并提示 `python scripts/kwik_sync17.py`）；
独立消费侧可 `KWIK_CXX17_VERIFY=OFF` 关闭。改动 `packages/` 后同步快照：
`python scripts/kwik_sync17.py`。

## 4.3 安装 SDK
安装前缀默认落构建树（哪里构建就安装哪里）：
```
cmake --install build               # → build/install（Debug SDK）
cmake --install build-release       # → build-release/install（Release SDK）
```
要装到别处：configure 时 `-DCMAKE_INSTALL_PREFIX=<路径>` 一次定死。

## 4.4 新建工程（两条集成路径）
**路径 A · cxx17 经典集成**（C++17 工具链 / NDK——样板 `examples\external17\`）：
```cmake
set(KWIK_BUILD_STD cxx17 CACHE STRING "" FORCE)      # 锁快照分支
set(KWIK_CXX17_VERIFY OFF CACHE BOOL "" FORCE)       # 快照即交付物（免 Python）
set(KWIK_CXX17_TESTS OFF CACHE BOOL "" FORCE)        # 跳过仓内测试 target
add_subdirectory(<kwik-ui 仓库路径> kwik-ui-build)
target_link_libraries(my-app PRIVATE kwik)           # 聚合 target（含 chart/gauge）
```
应用代码 `#include "kwik/**.h"`（快照经典链），异步用回调核心
（`Scheduler::postWorker/postMain`、Channel 回调 handler）。

**路径 B · cxx26 模块集成**（SDK 消费——样板 `examples\external\`，构建
`examples\external\build.bat`）：
```bash
cmake -B build -G Ninja -DCMAKE_PREFIX_PATH=<本仓库>/build-release/install \
      -DCMAKE_BUILD_TYPE=Release
# CMakeLists.txt 内：
find_package(kwik-ui REQUIRED)
kwik_js(<target> ENTRY js/main.js)   # Debug=文件系统热重载 / Release=嵌入字节码
```
反射旗标与链接保序由包配置自动注入，消费者零额外设置。两路径的 API 差异
（协程糖 ↔ 回调迁移写法）见 [docs/双模式构建与集成指南.md](docs/双模式构建与集成指南.md) §五。

**路径 C · Android 应用**（NativeActivity 壳 + JS 字节码嵌入，样板
`examples\external-android\`）：

```powershell
cd examples\external-android
cmake -B build-android -G Ninja `
      -DCMAKE_MAKE_PROGRAM="C:/software/ninja-win/ninja.exe" `
      -DCMAKE_TOOLCHAIN_FILE="C:/software/android-ndk-r27c/build/cmake/android.toolchain.cmake" `
      -DCMAKE_ANDROID_NDK="C:/software/android-ndk-r27c" `
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 `
      -DKWIK_BUILD_STD=cxx17 -DKWIK_BUILD_TYPE=Release
cmake --build build-android -j
python build_apk.py --install      # aapt2 → 塞 so → zipalign → 签名 → adb 安装
```

环境安装、应用编写（dp 口径 / 系统返回 / 布局要点）与调试见
[docs/Android开发指南.md](docs/Android开发指南.md)。

**路径 D · HarmonyOS 应用**（ArkTS 薄壳 + XComponent + JS 字节码嵌入，样板
`examples\external-harmony\`）：

```powershell
cd examples\external-harmony
cmake -B build-ohos -G Ninja `
      -DCMAKE_MAKE_PROGRAM="C:/software/Huawei/command-line-tools/sdk/default/openharmony/native/build-tools/cmake/bin/ninja.exe" `
      -DCMAKE_TOOLCHAIN_FILE="C:/software/Huawei/command-line-tools/sdk/default/hms/native/build/cmake/hmos.toolchain.cmake" `
      -DOHOS_SDK_NATIVE="C:/software/Huawei/command-line-tools/sdk/default/openharmony/native" `
      -DHMOS_SDK_NATIVE="C:/software/Huawei/command-line-tools/sdk/default/hms/native" `
      -DOHOS_ARCH=arm64-v8a -DKWIK_BUILD_TYPE=Release
cmake --build build-ohos --target entry -j      # 勿裸 --build（g3d 不在鸿蒙范围）
cd hap
C:\software\Huawei\command-line-tools\bin\hvigorw.bat --mode module -p module=entry@default -p product=default assembleHap --no-daemon
# 再经 hap-sign-tool 签名（见手册 §3.6）→ hdc install
```

环境安装、HAP 打包与签名、应用编写（vp 口径 / 沉浸式 / 系统返回）与调试见
[docs/HarmonyOS开发指南.md](docs/HarmonyOS开发指南.md)。

**路径 E · Linux ARM**（Buildroot/WSL 交叉构建，样板
`examples\external-linux-arm`（Weston Vulkan）、
`examples\external-linux-arm-gles`（Weston GLES 3.0）、
`examples\external-linux-arm-drm`（DRM 裸屏 Vulkan）与
`examples\external-linux-arm-drm-gles`（DRM 裸屏 GLES 3.0））：

```bash
cmake --preset linux-aarch64             # Wayland/Weston Vulkan 档
cmake --build build-aarch64 -j"$(nproc)" && cmake --install build-aarch64

cmake --preset linux-aarch64-gles        # Wayland/Weston OpenGL ES 3.0（不依赖 Vulkan）
cmake --build build-aarch64-gles -j"$(nproc)" && cmake --install build-aarch64-gles

cmake --preset linux-aarch64-drm         # DRM 裸屏 Vulkan 档（独立构建树/安装前缀）
cmake --build build-aarch64-drm -j"$(nproc)" && cmake --install build-aarch64-drm

cmake --preset linux-aarch64-drm-gles    # DRM 裸屏 OpenGL ES 3.0（不依赖 Vulkan）
cmake --build build-aarch64-drm-gles -j"$(nproc)" && cmake --install build-aarch64-drm-gles
```

SDK 默认取 `$HOME/rk3566/SDK`（`KWIK_AARCH64_SDK` 覆盖）；停 Weston、部署、
屏幕与输入适配见
[docs/linux-arm/Linux ARM 开发指南.md](docs/linux-arm/Linux%20ARM%20开发指南.md)。

## 4.5 测试

```bash
# 单元测试（纯逻辑，不依赖窗口/GPU；完整门禁用 cd build && ctest）
./test/kwik_unit_tests

# 冒烟测试（在 build/test 目录运行）：遍历示例逐个跑 N 帧自动退出 + 扫描错误输出
cd build/test
python ../../test/tools/smoke.py                    # 全部 50 示例，默认 40 帧
python ../../test/tools/smoke.py glass layer car    # 只跑指定示例
python ../../test/tools/smoke.py --frames 400       # 加长帧数（动画路径压测）
python ../../test/tools/smoke.py --validation       # 开 Vulkan 验证层抓规格违规
python ../../test/tools/smoke.py --exclude g3d,docs,video_stream,video_media
# --exclude：逗号分隔排除（cxx17 构建树用——video/g3d 三方链未入 cxx17）

# 性能门禁（在 build/test 目录运行；也可在 build 下 ctest -L perf）
python ../../test/tools/perf_gate.py                # 10/20/60Hz 压测 + frameStats 阈值

# 手动运行单个示例（正常窗口，目视检查）
./example.exe glass
```

- 通过判定：退出码 0（冒烟模式下等于 Log 错误计数）且输出无 `[Error]` / `Assertion` / `DEVICE_LOST`
- 环境变量 `KWIK_VALIDATION=1/0` 可强制开/关验证层（`--validation` 即封装此项）
- 交付门禁、版本发布流程、工具链前置与 FFmpeg LGPL 合规见 [docs/交付与发布.md](docs/交付与发布.md)；快速卫生门禁与 CI 同口径：`python scripts/kwik_gate17.py --only-hygiene`。

# 5. 第三方组件与致谢

本仓库以快照方式内嵌以下第三方库（版本 / 提取规则 / 补丁登记见 [third_party/README.md](third_party/README.md)）：

| 组件 | 许可 | 上游 |
|---|---|---|
| QuickJS-ng | MIT | [quickjs-ng/quickjs](https://github.com/quickjs-ng/quickjs) |
| FreeType | FTL + GPLv2 | [freetype/freetype](https://github.com/freetype/freetype) |
| HarfBuzz | MIT | [harfbuzz/harfbuzz](https://github.com/harfbuzz/harfbuzz) |
| stb | Public Domain / MIT | [nothings/stb](https://github.com/nothings/stb) |
| nanosvg | zlib | [memononen/nanosvg](https://github.com/memononen/nanosvg) |
| simdjson | Apache-2.0 | [simdjson/simdjson](https://github.com/simdjson/simdjson) |
| FFmpeg | LGPL-2.1+（configure `--disable-gpl`） | [FFmpeg/FFmpeg](https://github.com/FFmpeg/FFmpeg) |
| fastgltf | MIT | [spnda/fastgltf](https://github.com/spnda/fastgltf) |
| msdfgen | MIT | [Chlumsky/msdfgen](https://github.com/Chlumsky/msdfgen) |

感谢这些优秀的开源项目；各库的许可文本随快照内嵌于对应目录。

# 6. 许可

本仓库代码采用 [MIT License](LICENSE) 发布。

第三方组件各自遵循上表所列许可。其中 FFmpeg 按 LGPL-2.1+（已禁用 GPL 组件）静态链接，依据 LGPL 义务，可按 [third_party/README.md](third_party/README.md) 的快照登记自行重链接目标文件。
