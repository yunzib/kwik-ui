# KwiK UI Linux Wayland 开发指南

> 文档导航：[docs/README.md](README.md) · [平台与后端支持矩阵](平台与后端支持矩阵.md)
>
> 适用平台：**Linux 桌面（x86_64/桌面发行版）+ Wayland 合成器（Weston/GNOME/KDE/Sway 等）**
> 支持后端：**Vulkan（默认主线）**、**Desktop OpenGL 3.3 Core（Wayland EGL）**
> 参考验证环境：Ubuntu + Weston headless（CI）/桌面 Wayland 会话 + Mesa llvmpipe/lavapipe 或硬件驱动
>
> 其他平台：[X11 开发指南](X11开发指南.md) ·
> [Linux ARM 开发指南总览](linux-arm/Linux%20ARM%20开发指南.md)（Buildroot 嵌入式 Weston/DRM × Vulkan/GLES）

## 1. 适用场景与支持组合

| 组合 | 构建方式 | 状态 | 前置 |
|---|---|---|---|
| Wayland + Vulkan | `cmake --preset linux-gcc`（cxx26 主线）或 cxx17 手动配置 | ✅ 可用 | Vulkan loader/ICD、Vulkan 头、`slangc`、Wayland 开发包 |
| Wayland + OpenGL 3.3 Core | `KWIK_RENDER_VULKAN=OFF` + `KWIK_RENDER_OPENGL=ON`（cxx26/cxx17 均可） | ✅ 可用 | `libEGL.so.1`、`libwayland-egl.so.1`、GL 3.3 驱动；不需要 Vulkan SDK/slangc |
| Wayland + Vulkan + OpenGL 同时编入 | Vulkan 保持 ON + `KWIK_RENDER_OPENGL=ON` | ✅ 可用 | 两套运行库；默认 Vulkan，运行时 `KWIK_RENDER_BACKEND=gl` 切换 |
| Wayland + GLES 3.0 | 仅面向嵌入式 Linux（Buildroot / RK3566 等） | 见 ARM 分册 | 见 [Weston GLES 开发指南](linux-arm/Linux%20ARM%20Weston%20GLES%20开发指南.md) |

> 本指南只覆盖**桌面 Linux Wayland**。Buildroot ARM 上的 Weston（Vulkan/PanVK 或 vendor libmali GLES）
> 使用交叉工具链与独立预设，见 [Linux ARM 开发指南总览](linux-arm/Linux%20ARM%20开发指南.md)。
> 桌面 Linux 使用 Xorg/X11 时见 [X11 开发指南](X11开发指南.md)。

## 2. 环境与依赖

### 2.1 编译工具链

- CMake ≥ 4.3.2、Ninja ≥ 1.13、Git；
- cxx26 主线：GCC ≥ 16.2（支持 P2996 反射与 C++26 模块）；
- cxx17 快照线：支持 C++17 的 GCC/Clang（消费 `packages_gen17/`，无需模块/反射/Python）。

### 2.2 系统依赖（Ubuntu/Debian 系示例）

```bash
# Wayland 窗口后端开发依赖（pkg-config 查找）
sudo apt install -y build-essential git ninja-build pkg-config \
  libwayland-dev libdecor-0-dev

# Vulkan 构建（Vulkan 后端需要；GL-only 不需要）
sudo apt install -y libvulkan-dev
# 运行期 Vulkan 驱动（按机器 GPU 选择；无 GPU/CI 可安装 lavapipe）
sudo apt install -y mesa-vulkan-drivers

# OpenGL 3.3 / EGL 运行期依赖（GL-only 或双后端需要）
sudo apt install -y libegl1 libgl1-mesa-dri libwayland-egl1
```

说明：

- `packages/platform` 的 Wayland 后端通过 `pkg-config` 检查 `wayland-client` 与 `libdecor-0`；
  缺少任一包会在 configure 阶段失败；
- GL/GLES 后端使用 `third_party/khronos/` 头 + 运行时 `dlopen("libEGL.so.1")` /
  `libwayland-egl.so.1`，不要求编译机安装 EGL/wayland-egl 的 `-dev` 头文件包；
- Vulkan 构建还需要 `slangc`（Vulkan SDK 或单独安装）。GL-only 构建完全不执行 Vulkan/slangc 检测。

验证依赖：

```bash
pkg-config --modversion wayland-client libdecor-0
vulkaninfo --summary   # Vulkan 路线检查 ICD；GL-only 可跳过
```

## 3. 构建

### 3.1 默认 Vulkan 构建（cxx26 主线）

```bash
# 仓库根
cmake --preset linux-gcc
cmake --build build-linux-gcc162 -j"$(nproc)"
# Release 档：cmake --preset linux-gcc-release && cmake --build build-release-linux -j
```

预设已设置：`KWIK_PLATFORM_BACKEND=wayland`、Vulkan 默认 ON、
`KWIK_ENABLE_VIDEO=ON`、`KWIK_VIDEO_FFMPEG=OFF`（不编 FFmpeg）。
产物在 `build-linux-gcc162/test/example`（Linux 可执行名无 `.exe`）。

### 3.2 cxx17 快照线（可选）

```bash
cmake -B build-cxx17-linux -G Ninja \
  -DKWIK_BUILD_STD=cxx17 \
  -DKWIK_PLATFORM_BACKEND=wayland \
  -DKWIK_ENABLE_VIDEO=OFF
cmake --build build-cxx17-linux -j"$(nproc)"
```

### 3.3 OpenGL-only 构建（不依赖 Vulkan SDK / slangc）

```bash
cmake -S . -B build-linux-gl -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DKWIK_PLATFORM_BACKEND=wayland \
  -DKWIK_RENDER_VULKAN=OFF \
  -DKWIK_RENDER_OPENGL=ON
cmake --build build-linux-gl --target example -j"$(nproc)"
```

GL-only 构建不执行 `find_package(Vulkan)`、不编译 Slang 着色器，使用预生成的 GLSL 330 头；
运行时只需系统 EGL/GL 与 GL 3.3 驱动。

### 3.4 同时包含 Vulkan + OpenGL

```bash
cmake -S . -B build-linux-both -G Ninja \
  -DKWIK_PLATFORM_BACKEND=wayland \
  -DKWIK_RENDER_OPENGL=ON
cmake --build build-linux-both --target example -j"$(nproc)"
```

默认后端仍为 Vulkan，需要 OpenGL 时运行时显式指定（见 §4.2）。

### 3.5 独立应用 / SDK 集成

- cxx26 SDK：`cmake --build build-linux-gcc162 -j && cmake --install build-linux-gcc162`
  （默认前缀 `build-linux-gcc162/install`），外部工程 `find_package(kwik-ui)` 用法见
  [双模式构建与集成指南](双模式构建与集成指南.md)；
- cxx17 源级集成：`examples/external17/`；
- 示例模板 cxx26：`examples/external/`。

## 4. 运行

### 4.1 在 Wayland 会话内启动示例

```bash
export XDG_RUNTIME_DIR=/run/user/$(id -u)   # 或已有桌面会话环境
export WAYLAND_DISPLAY=wayland-0            # 按实际 socket 调整（如 wayland-1）
cd build-linux-gcc162/test
./example glass                             # 默认 Vulkan / 或 GL-only 构建的 OpenGL
```

- 资源定位：示例默认字体/JS 使用仓库 `resources/fonts` 与 `test/ui/` 相对路径，需在 `build.../test` 目录运行；
- 若 `WAYLAND_DISPLAY` 无效或不在 Wayland 会话内，窗口创建失败（EGL/Vulkan WSI 均需要有效合成器）。

### 4.2 后端选择

```bash
# 默认（单后端构建自动使用该后端；多后端构建默认 Vulkan）
./example glass
# 显式选择 OpenGL（仅当构建包含 OpenGL 后端）
KWIK_RENDER_BACKEND=gl ./example glass
# 显式选择 Vulkan
KWIK_RENDER_BACKEND=vulkan ./example glass
```

未编译后端不会自动回退：例如 GL-only 构建传 `KWIK_RENDER_BACKEND=vulkan` 会启动失败并打印
`unsupported backend type: Vulkan`。启动日志会打印实际后端：

```text
[render] backend = Vulkan
```

或：

```text
[render] backend = OpenGL 3.3 Core
[GL] EGL 1.5 vendor=Mesa version=...
[GL] context ready: profile=GL 3.3 Core vendor=Mesa renderer=... version=... glsl=...
```

### 4.3 无桌面会话环境（CI / SSH）

在有 Wayland 合成器的主机上可直接运行；无桌面会话时可用 Weston headless 提供合成器，
并配合 Mesa lavapipe 作为软件 Vulkan ICD（或 GL-only + llvmpipe）：

```bash
# 仅示例：启动 headless Wayland 合成器（socket 名按需修改）
XDG_RUNTIME_DIR=/tmp/xdg-runtime
mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
XDG_RUNTIME_DIR="$XDG_RUNTIME_DIR" weston --backend=headless --socket=wayland-0 &
export XDG_RUNTIME_DIR="/tmp/xdg-runtime"
export WAYLAND_DISPLAY=wayland-0
```

## 5. 验证与测试

```bash
# 纯逻辑单测 / golden / perf（按构建树）
ctest --test-dir build-linux-gcc162 --output-on-failure
# 图像基线门禁（Linux 需固定字体/驱动环境；Windows 生成的基线跨平台存在字体差异）
ctest --test-dir build-linux-gcc162 --output-on-failure -L golden

# 隐藏窗冒烟（自动跑默认示例集）
cd build-linux-gcc162/test
python ../../test/tools/smoke.py --offscreen

# GL-only 冒烟与回归（需 GL 构建树）
cd build-linux-gl/test
KWIK_RENDER_BACKEND=gl python ../../test/tools/smoke.py --offscreen

# 单帧回读（PPM）检查
KWIK_SMOKE_FRAMES=5 KWIK_SMOKE_OFFSCREEN=1 KWIK_RENDER_BACKEND=gl \
  KWIK_CAPTURE=out.ppm ./example glass
```

本仓库 Linux Wayland（Mesa llvmpipe/EGL + lavapipe）验证记录：

- GL-only 构建、smoke 50/50 通过；
- 桌面 GL 与 Vulkan 同机 7 个 golden 场景对比 `maxdiff ≤ 2`、超差 0；
- `glass` 液态玻璃、圆角/渐变/文本/图片/裁剪与输入路径正常。

> 若在无 GPU 环境跑 Vulkan：确认已安装 `mesa-vulkan-drivers`（lavapipe）
> 或设置 `VK_ICD_FILENAMES` 指向可用 ICD；`vulkaninfo --summary` 应列出物理设备。
> Windows 生成的 `test/golden/*.png` 基线在 Linux 上可能因字体度量差异不直接通过，
> Linux 验证优先使用“同机 Vulkan vs OpenGL 输出对比”，正式基线需在固定 Linux 环境重新生成。

## 6. 常见问题

| 现象 | 原因 / 处理 |
|---|---|
| configure 报找不到 `wayland-client` 或 `libdecor-0` | 安装 `libwayland-dev`、`libdecor-0-dev`；确认 `pkg-config` 可用且 `PKG_CONFIG_PATH` 正确 |
| 运行报 `libwayland-egl.so.1: cannot open shared object file` | 安装 `libwayland-egl1`（Mesa）或确认系统 Wayland 运行库完整 |
| `[GL] 加载 libEGL 失败` | 安装 Mesa EGL 运行库（`libegl1`），或检查 `LD_LIBRARY_PATH` 是否指向了错误库 |
| `[GL] EGL 显示初始化失败` | 不在有效 Wayland 会话：检查 `WAYLAND_DISPLAY`、`XDG_RUNTIME_DIR` 与合成器 socket |
| Vulkan `Failed to initialize render backend` / 无物理设备 | 缺少 Vulkan ICD 或驱动：`vulkaninfo --summary`；安装 GPU 驱动或 lavapipe |
| CMake 找不到 `slangc` | Vulkan 构建需要 Vulkan SDK/slangc；无 Vulkan 环境改用 §3.3 GL-only 构建 |
| `unsupported backend type: OpenGL` | 当前构建未编入 OpenGL：重新配置 `-DKWIK_RENDER_OPENGL=ON` |
| `OpenGL 3.3 Core 需要 GL >= 3.3` | 驱动/软件渲染版本不足（如 llvmpipe 需支持 GL 3.3）；升级 Mesa 或改用 Vulkan |
| 窗口空白 / 字体缺失 | 在 `build.../test` 目录运行，确认 `resources/fonts` 路径存在；查看 `[demo] js/fonts` 日志 |
| 中文输入无候选窗/不提交 | 检查合成器与桌面会话是否提供 text-input 协议；无协议时应用内键盘兜底 |

## 7. 已知限制与边界

- 桌面 Wayland 首版支持 **Vulkan** 与 **Desktop OpenGL 3.3 Core**；不提供 GL 2.1/GLES 桌面 path；
  GLES 3.0 仅接通嵌入式 Linux（见 ARM 分册）；
- 不支持 macOS/iOS 与 `Software`/`Metal` 后端；
- Wayland 窗口/输入/IME/剪贴板/分数缩放/客户端光标由 `PlatformWindowWayland` 提供，
  需要合成器支持对应协议（缺失时降级，如分数缩放回退整数 scale、IME 缺失回落应用内键盘）；
- 窗口图标/自由形状与 X11 同边界暂不支持；Vulkan 与 OpenGL 均不自动回退，失败需显式排查驱动或改后端；
- 相关参考：[渲染后端选择指南](渲染后端选择指南.md)、[双模式构建与集成指南](双模式构建与集成指南.md)、
  [平台与后端支持矩阵](平台与后端支持矩阵.md)。
