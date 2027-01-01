# KwiK UI Windows 开发指南

> 文档导航：[docs/README.md](README.md) · [平台与后端支持矩阵](平台与后端支持矩阵.md)
>
> 适用平台：**Windows 10/11 x64（Win32 窗口后端）**
> 支持后端：**Vulkan（主线默认）**、**Desktop OpenGL 3.3 Core（Win32 WGL）**
> 参考环境：Windows 11 + VS Code + CMake 4.3.2 + Ninja 1.13 + GCC 16.2（niXman MinGW-w64）

## 1. 适用场景与支持组合

| 组合 | 构建方式 | 状态 | 前置 |
|---|---|---|---|
| Win32 + Vulkan（默认） | `cmake --preset gcc`（cxx26 主线）或 cxx17 | ✅ 可用 | Vulkan SDK 1.4 + `slangc`；Vulkan 1.1+ 显卡驱动 |
| Win32 + OpenGL 3.3 Core | `KWIK_RENDER_VULKAN=OFF` + `KWIK_RENDER_OPENGL=ON`（`build-gl` 流程） | ✅ 可用 | 显卡驱动提供 GL 3.3 Core；不需要 Vulkan SDK/slangc |
| Win32 + Vulkan + OpenGL 双后端 | Vulkan 保持 ON + `KWIK_RENDER_OPENGL=ON` | ✅ 可用 | 两套运行库；默认 Vulkan，运行时用环境变量切 GL |
| Win32 + GLES 3.0 | — | ❌ 不支持 | GLES profile 仅支持 Linux `wayland` / `drm` |
| Win32 + 仅 OpenGL 2.1/3.0 | — | ❌ 不支持 | 最低要求 OpenGL 3.3 Core；不提供 ANGLE/D3D 兼容路径 |

> Android / HarmonyOS 开发见各自开发指南；Linux 平台见 [Linux Wayland 开发指南](Linux%20Wayland%20开发指南.md)、
> [X11 开发指南](X11开发指南.md)、[Linux ARM 开发指南总览](linux-arm/Linux%20ARM%20开发指南.md)。

## 2. 环境配置

### 2.1 必装工具

| 工具 | 版本 | 说明 |
|---|---|---|
| CMake | ≥ 4.3.2 | 需在 `PATH` 中；preset 直接调用 `gcc`/`g++` 或 `clang`/`clang++` |
| Ninja | ≥ 1.13 | 需在 `PATH` 中（或 `CMAKE_MAKE_PROGRAM` 指定） |
| GCC（主工具链） | 16.2（niXman `x86_64-16.2.0-release-posix-seh-ucrt-rt_v14-rev1`） | cxx26 主线必需（C++26 模块 + P2996 反射）；也支持 cxx17 兼容线 |
| Clang（可选） | Clang 23（llvm-mingw，libc++） | 仅 cxx17 快照线（`clang` 预设）；clang 主线反射口径已退役 |
| Vulkan SDK | 1.4（或含 `slangc` 的 SDK） | 仅 Vulkan 构建需要；GL-only 不需要 |
| Git Bash + `mingw32-make` | 随 Git for Windows / MinGW 安装 | 仅 FFmpeg 视频后端构建需要；缺失自动降级 Null 播放器 |
| Python 3 | 测试/golden/perf/门禁脚本 | 仅运行脚本时需要 |

> 编译器统一放在 `PATH`：CMakePresets 中的 `gcc` / `g++` / `clang` / `clang++` 按名称查找。
> 如果使用其他安装目录，可在命令行覆盖 `-DCMAKE_C_COMPILER=... -DCMAKE_CXX_COMPILER=...`。

### 2.2 可选依赖

- **FFmpeg**（视频扩展）：无需预装；构建时由 `cmake/FFmpeg.cmake` 调 Git Bash + `mingw32-make`
  编最小 LGPL 静态库，产物缓存在 `build/ffmpeg-build`。缺失工具时自动降级为 Null 播放器，
  也可 `-DKWIK_VIDEO_FFMPEG=OFF` 显式关闭。
- **字体**：示例默认读取仓库 `resources/fonts`（或在可执行文件同目录放 `fonts/`）；
  系统字体作为兜底（微软雅黑/黑体/宋体）。
- **三方可复用**：同一构建目录首次编译后，后续 configure/build 自动复用已有三方静态库
  （quickjs/freetype/harfbuzz/nanosvg/simdjson/fastgltf）；需要强制重编时传
  `-DKWIK_FORCE_REBUILD_THIRDPARTY=ON`（清除当前构建目录三方产物后重编，自动复位）。

## 3. 构建

### 3.1 默认 Vulkan 构建（cxx26 主线）

```powershell
# 仓库根（PowerShell）
cmake --preset gcc
cmake --build build -j
# Release 档：cmake --preset gcc-release && cmake --build build-release -j
```

- 构建树：`build/`（Debug）或 `build-release/`（Release）；
- 产物：`build/test/example.exe`（多示例演示程序）及单测/探针；
- 构建类型也可用 `-DCMAKE_BUILD_TYPE=Debug|Release|MinSizeRel` 或 `-DKWIK_BUILD_TYPE=...` 显式指定。

### 3.2 cxx17 快照线

```powershell
# GCC cxx17
cmake -B build-cxx17 -G Ninja -DKWIK_BUILD_STD=cxx17
cmake --build build-cxx17 -j
# Clang 23 / libc++（preset）
cmake --preset clang
cmake --build build-clang -j
```

cxx17 消费 `packages_gen17/` 入仓快照，无模块/反射/转译/Python；
默认 configure 会做快照新鲜度校验（消费侧无 Python 时可 `-DKWIK_CXX17_VERIFY=OFF`）。

### 3.3 OpenGL-only 构建（不依赖 Vulkan SDK / slangc）

```powershell
cmake -S . -B build-gl -G Ninja `
  -DCMAKE_BUILD_TYPE=Debug `
  -DKWIK_RENDER_VULKAN=OFF `
  -DKWIK_RENDER_OPENGL=ON
cmake --build build-gl --target example -j
```

GL-only 构建不执行 `find_package(Vulkan)`、不编 Slang 着色器，使用预生成 GLSL 330 头文件；
链接系统 `opengl32`/`gdi32`/`user32`，运行时使用显卡驱动的 OpenGL 3.3 Core。

### 3.4 同时编入 Vulkan + OpenGL

```powershell
cmake -S . -B build-both -G Ninja `
  -DKWIK_RENDER_OPENGL=ON
cmake --build build-both --target example -j
```

两个后端都可用时**默认 Vulkan**，需要 GL 时运行时显式指定（见 §4.2）；不做自动探测/回退。

### 3.5 独立应用 / SDK 集成

```powershell
# 1) 构建并安装 SDK（默认前缀 <构建树>/install）
cmake --build build-release -j
cmake --install build-release

# 2) 消费示例（cxx26 find_package）
cd examples\external
.\build.bat
# 或：cmake -B build -G Ninja -DCMAKE_PREFIX_PATH=..\..\build-release\install
#     cmake --build build -j
```

- cxx26 SDK 消费模板：`examples/external/`（`main.cpp` + `CMakeLists.txt` + `build.bat`）；
- cxx17 源级集成模板：`examples/external17/`；
- `kwik_js(target ENTRY app.js)`：Debug 从文件系统加载 + 热重载；Release 编译为字节码嵌入 exe；
- 详细集成/双模式见 [双模式构建与集成指南](双模式构建与集成指南.md)。

## 4. 运行

### 4.1 运行内置示例

```powershell
cd build\test
.\example.exe glass          # 液态玻璃示例
.\example.exe button         # 按钮示例
.\example.exe ../../test/ui/mypage.js   # 任意 JS 入口（未注册名按路径加载）
```

- 也可在 `build` 根直接运行 `.\test\example.exe`（需注意相对 JS/字体路径）；
- 默认字体/资源路径见 `test/example.cpp` 与 `test/tools/smoke.py`。

### 4.2 后端选择（PowerShell）

```powershell
# 默认（单后端自动使用该后端；多后端默认 Vulkan）
.\example.exe glass
# 显式指定 OpenGL / Vulkan（仅当该后端编入）
$env:KWIK_RENDER_BACKEND = "gl"
.\example.exe glass
$env:KWIK_RENDER_BACKEND = "vulkan"
.\example.exe glass
Remove-Item Env:KWIK_RENDER_BACKEND
```

- 值：`vulkan` / `gl` / `gles`（别名 `opengl` / `opengles`）；
- GL-only 构建无需设置环境变量；设置未编译后端会启动失败并打印 `unsupported backend type: ...`；
- 启动日志确认实际后端：`[render] backend = Vulkan` 或 `[render] backend = OpenGL 3.3 Core` +
  `[GL] context ready: profile=GL 3.3 Core ...`。

### 4.3 抓帧与调试

```powershell
cd build\test
$env:KWIK_CAPTURE = "out.ppm"
$env:KWIK_SMOKE_FRAMES = "5"
.\example.exe glass
Remove-Item Env:KWIK_CAPTURE, Env:KWIK_SMOKE_FRAMES
```

`KWIK_CAPTURE` 从主 FBO 回读 PPM（默认 480×800 或按示例尺寸），用于截图/golden 验证。
调试输出支持 `KWIK_CRASH_TEST=1` 等崩溃自检开关（见 `packages/app/src/crash_reporter.cpp`）。

## 5. 验证与测试

```powershell
# 纯逻辑单测（无窗口/GPU 依赖）
.\build\test\kwik_unit_tests.exe
.\build\test\kwik_js_tests.exe
# ctest（含 golden/perf；perf 依赖显示/GPU）
ctest --test-dir build --output-on-failure
# 只跑非 perf 项（快速验证逻辑/golden/探针）
ctest --test-dir build -E perf_gate --output-on-failure

# 冒烟（无窗渲染，自动跑默认 50 示例 + 错误扫描）
cd build\test
python ..\..\test\tools\smoke.py --offscreen
# 渲染后端冒烟（GL-only 构建）
$env:KWIK_RENDER_BACKEND = "gl"
python ..\..\test\tools\smoke.py --frames 40 --offscreen

# Golden 回归（GL-only 构建）
ctest --test-dir build-gl --output-on-failure -L golden
# 或手工抓帧对比
python ..\..\test\tools\golden.py --exe .\example.exe --backend gl --frames 5 --keep glass view text
```

说明：

- `smoke.py --validation` 透传 Vulkan 验证层（需构建时 `-DKWIK_ENABLE_VALIDATION=ON`）；
- GL-only 与 Vulkan 同机输出对比可作为 GL 后端回归口径（Windows 驱动下 7 场景对比；
  Linux 见 [Linux Wayland 开发指南](Linux%20Wayland%20开发指南.md)）；
- Golden 基线随有意视觉变更更新：`cd build/test && python ../../test/tools/golden.py --update`。

## 6. 常见问题

| 现象 | 原因 / 处理 |
|---|---|
| `CMAKE_C_COMPILER` / `gcc` 找不到 | 确认 GCC 16.2 / Clang 已加入 `PATH`，或命令行显式 `-DCMAKE_C_COMPILER=...` |
| configure 报反射/模块不支持 | cxx26 主线需要 GCC ≥16.2（P2996 反射 + `import std`）；Clang 仅支持 cxx17 快照线 |
| 找不到 `slangc` / Vulkan 初始化失败 | 安装 Vulkan SDK（含 `slangc`）与显卡驱动；或改用 §3.3 GL-only 构建（不依赖 Vulkan） |
| `[GL] OpenGL 3.3 Core 需要 GL >= 3.3` | 显卡驱动过旧/使用基础显示驱动；升级显卡驱动或改用 Vulkan 后端 |
| 运行缺 `libstdc++-6.dll` / `libwinpthread-1.dll` | 使用本仓库同款 niXman GCC 16.2（默认 `-static` 内嵌运行时）；避免混用旧版 DLL |
| 报 `stdc++exp` 相关缺库/入口点 | 仅 GCC15+ cxx26 需要 `stdc++exp`；cxx17 使用 compat 回退，勿手动给 cxx17 加该库 |
| FFmpeg 未编入 / 视频示例为 Null | 检查 Git for Windows 的 `bash.exe` 与 `mingw32-make` 是否可用；或显式 `-DKWIK_VIDEO_FFMPEG=OFF` 接受降级 |
| 中文乱码/字体缺失 | 确认 `resources/fonts` 或 exe 同目录 `fonts/NotoSansSC-Regular.ttf`；系统字体作兜底 |
| 窗口样式/输入问题 | Win32 后端支持 IME（`ImePolicy` Lazy/Attached/Disabled）、剪贴板、高 DPI；`fullscreen` 目前仅在 Wayland/X11 完整接通，Win32 走普通窗口 |
| `perf_gate` 在部分终端失败 | 确认使用支持 UTF-8 的终端/Python（`$env:PYTHONUTF8='1'`），或先跑 `ctest -E perf_gate` 验证逻辑与 golden |

## 7. 已知限制

- Vulkan 为默认/全功能；OpenGL 3.3 Core 为兼容路径，最低仅 GL 3.3，不支持 GL2.1/3.0/ANGLE；
- 不做后端自动探测/失败回退；请求未编译/初始化失败的后端会直接报错；
- Win32 窗口装饰使用系统标题栏；无边框/拖拽区形状与自由形状窗口的完整能力见
  [X11 开发指南](X11开发指南.md)/Wayland 平台说明（Win32 侧按需补齐）；
- 仅 Windows 10/11 x64 支持；32 位、Windows 7 及更早版本不在当前范围；
- FFmpeg 视频扩展依赖 Git Bash + `mingw32-make`；缺失时自动降级 Null 播放器；
- Android/HarmonyOS 仅 Vulkan，不接入 GL/GLES。
