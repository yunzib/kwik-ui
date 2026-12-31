# VMware Ubuntu 26.04 无 GPU 迁移：原生 Wayland + Vulkan lavapipe

> 记录日期：2026-12-02（0.2.12 迁移）；2026-12-03 增补 0.2.13 空闲事件驱动（§4.5、§6.5）
> 目标：把 KwiK UI 从 Windows/MinGW 迁到 VMware 上的 Ubuntu 26.04，无 GPU 直通，
> 显示走 **原生 Wayland（xdg-shell）**，渲染走 **Vulkan 软件实现（Mesa lavapipe）**。
> 本文是实际执行记录，不是方案草稿：命令、版本、踩坑与最终门禁结果均来自本机。

---

## 0. 结论摘要

| 项 | 结果 |
|---|---|
| 系统 | Ubuntu 26.04.1 LTS（VMware 虚拟机，x86_64） |
| 显示会话 | GNOME Wayland（`WAYLAND_DISPLAY=wayland-0`，保留 XWayland `DISPLAY=:0`） |
| GPU | 无直通；Mesa 26.0.8 llvmpipe / lavapipe（LLVM 21.1.8），Vulkan 1.4.335 |
| 编译器 | **GCC 16.2.0**（源码安装到 `~/.local/gcc-16.2`）；系统 GCC 15.2.0 仅作引导 |
| 构建系统 | CMake 4.3.2（pip --user）+ Ninja 1.13.2 |
| 窗口后端 | 原生 Wayland 后端（`PlatformWindowWayland`，libdecor-0 核心，统一无边框） |
| 渲染 | Vulkan WSI `VK_KHR_wayland_surface` + lavapipe 软后端 |
| 构建 | 全量通过 |
| 窗口 | GNOME Wayland 下可见、可交互；无系统标题栏，标题栏由应用自绘 |
| 冒烟 | 普通 44/44，`--validation` 44/44 |
| 单测 | ctest 5/5 |
| 空闲 CPU | 事件驱动主循环；view 空闲 **≈0** 单核（0–0.2%，残差为 HMR 300ms 唤醒；改造前约 5%） |

### 0.5 快速上手（从零到跑起来的最小命令序列）

机器上的实际顺序，细节见对应章节：

```bash
# ① 系统依赖（§2.1，需 sudo）
sudo apt update
sudo apt install -y build-essential ninja-build pkg-config \
  libvulkan-dev vulkan-tools vulkan-validationlayers mesa-vulkan-drivers \
  libwayland-dev libdecor-0-dev \
  flex bison libgmp-dev libmpfr-dev libmpc-dev zlib1g-dev

# ② CMake 4.3.2（§2.2，apt 只有 4.2.3）
python3 -m pip install --user --break-system-packages "cmake==4.3.2"

# ③ Slang/SPIR-V 工具（§2.3，免 sudo 解包 + wrapper）
mkdir -p ~/package/slang-debs ~/.local/kwik-deps && cd ~/package/slang-debs
apt download slang-compiler spirv-tools
for f in *.deb; do dpkg-deb -x "$f" "$HOME/.local/kwik-deps"; done
# 再按 §2.3 建 ~/.local/bin/slangc wrapper（此处略）

# ④ GCC 16.2 源码安装（§3，迁移的关键前置；系统 g++-16 是 16.0.1 快照不能用）
#    configure/make/install 全过程见 §3.2

# ⑤ 环境变量（建议写进 ~/.bashrc；缺第 2 条运行时报 GLIBCXX_3.4.36 not found）
export PATH="$HOME/.local/gcc-16.2/bin:$HOME/.local/bin:$PATH"
export LD_LIBRARY_PATH="$HOME/.local/gcc-16.2/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

# ⑥ 配置 + 构建（§5）
cd /path/to/kwik-ui
cmake -S . -B build-linux-gcc162 -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_COMPILER="$HOME/.local/gcc-16.2/bin/gcc" \
  -DCMAKE_CXX_COMPILER="$HOME/.local/gcc-16.2/bin/g++" \
  -DKWIK_PLATFORM_BACKEND=wayland \
  -DKWIK_ENABLE_VIDEO=ON -DKWIK_VIDEO_FFMPEG=OFF
cmake --build build-linux-gcc162 -j"$(nproc)"

# ⑦ 运行（§5.3；需在 Wayland 会话内）
cd build-linux-gcc162/test
./example view          # 更多示例名见 §5.3 示例表

# ⑧ 门禁（§5.4）
python3 ../../test/tools/smoke.py               # 普通 44/44
python3 ../../test/tools/smoke.py --validation  # 验证层 44/44
cd .. && ctest --output-on-failure              # 5/5
```

---

迁移中真正卡住的两个问题都不是“写法问题”，而是**工具链版本**与 **Wayland WSI 语义**：

1. Ubuntu 自带的 `g++-16` 是 `16.0.1 20260322 (experimental)` 快照，其 `std` 模块与
   C 头文本声明冲突，`import std` 工程无法编译；必须换官方 GCC 16.2。
2. Wayland 的 `VkSurfaceCapabilitiesKHR.currentExtent` 常为 `undefined`
   （`UINT32_MAX`），swapchain 不能再用固定 800×600 兜底；同时 present 信号量
   必须按 swapchain 图像而非帧槽分配，否则触发 Vulkan 验证层 VUID 00067。

---

## 1. 环境基线

```text
$ cat /etc/os-release | head -3
PRETTY_NAME="Ubuntu 26.04.1 LTS"
NAME="Ubuntu"
VERSION_ID="26.04"

$ uname -r
7.0.0-44-generic

$ echo "$WAYLAND_DISPLAY $DISPLAY $XDG_RUNTIME_DIR"
wayland-0 :0 /run/user/1000
```

Vulkan 设备（`vulkaninfo --summary`）：

```text
apiVersion  = 1.4.335
driverName  = llvmpipe
driverInfo  = Mesa 26.0.8-1ubuntu0.3 (LLVM 21.1.8)
```

`/usr/share/vulkan/icd.d/lvp_icd.json` 存在。本机只装了软件 ICD，Vulkan loader 默认
就会选中 lavapipe；若机器上还有独显/核显 ICD，需要显式指定：

```bash
export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
```

系统编译器与“可用编译器”不是同一个：

```text
/usr/bin/g++        → GCC 15.2.0（Ubuntu 15.2.0-16ubuntu1）
/usr/bin/g++-16     → GCC 16.0.1 20260322 (experimental) [trunk r16-8246]
~/.local/gcc-16.2/bin/g++ → GCC 16.2.0（本次实际使用）
```

---

## 2. 依赖安装

### 2.1 apt 包（需要 sudo，由用户执行）

```bash
sudo apt update
sudo apt install -y \
  build-essential ninja-build pkg-config \
  libvulkan-dev vulkan-tools vulkan-validationlayers mesa-vulkan-drivers \
  libwayland-dev libdecor-0-dev \
  flex bison libgmp-dev libmpfr-dev libmpc-dev zlib1g-dev
```

本机实际版本：

| 包 | 版本 |
|---|---|
| libvulkan-dev | 1.4.341.0-1 |
| vulkan-tools | 1.4.341.0+dfsg1-1 |
| vulkan-validationlayers | 1.4.341.0-1 |
| mesa-vulkan-drivers | 26.0.8-1ubuntu0.3 |
| libwayland-dev | 1.24.0-2 |
| libdecor-0-dev | 0.2.5-1 |
| build-essential | 12.12ubuntu2.26.04.2 |
| ninja-build | 1.13.2 |

说明：

- 窗口生命周期（`xdg_surface`/`xdg_toplevel`、configure、move/resize/min/max）
  由 **libdecor-0 核心**管理，构建只需 `libdecor-0-dev`。装饰插件
  （GTK/Cairo）是运行时可选，本项目**不加载**——窗口统一无边框，标题栏自绘。
- 早期方案使用 `wayland-protocols` + `wayland-scanner` 生成 xdg-shell 代码；
  改走 libdecor 核心后已从构建中移除，不再需要这两个包（已装可保留，不影响）。
- 当前 Wayland 后端**不依赖 xkbcommon**：键盘用内置 evdev→Win32 VK 映射表，
  修饰键直接读 `wl_keyboard.modifiers` 的 xkb 索引。因此 `libxkbcommon-dev`
  不是必需依赖。
- `vulkan-validationlayers` 用于自查；默认不开，`KWIK_VALIDATION=1` 强制开启
  （冒烟 `--validation` 即如此），`KWIK_VALIDATION=0` 强制关闭。

### 2.2 CMake 4.3.2

仓库 `CMakeLists.txt` 要求 `cmake_minimum_required(VERSION 4.3.2)`，而 Ubuntu 26.04
apt 候选是 4.2.3，不够。用 pip 用户级安装（不动系统）：

```bash
python3 -m pip install --user --break-system-packages "cmake==4.3.2"
~/.local/bin/cmake --version    # cmake version 4.3.2
```

> `--break-system-packages` 仅用于 Ubuntu 26.04 的 PEP 668 外部管理 Python；
> 更干净的做法是 pipx。安装位置：`~/.local/lib/python3.14/site-packages`。

### 2.3 Slang / SPIR-V 工具（免 sudo 本地解包）

着色器由 Slang 编译为 SPIR-V。Ubuntu 的 `slang-compiler` 与 `spirv-tools` 不装进
系统，直接解包到用户目录：

```bash
mkdir -p ~/package/slang-debs ~/.local/kwik-deps
cd ~/package/slang-debs
apt download slang-compiler spirv-tools
for f in *.deb; do dpkg-deb -x "$f" "$HOME/.local/kwik-deps"; done
```

`slangc` 依赖同目录的 `libslang-compiler.so.0` 与 `spirv-opt`，用一个 wrapper
固定 `PATH` / `LD_LIBRARY_PATH`（`~/.local/bin/slangc`）：

```sh
#!/bin/sh
prefix="$HOME/.local/kwik-deps"
export PATH="$prefix/usr/bin:$PATH"
export LD_LIBRARY_PATH="$prefix/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$prefix/usr/bin/slangc" "$@"
```

```bash
chmod +x ~/.local/bin/slangc
export PATH="$HOME/.local/bin:$PATH"
slangc -version
```

包版本：`slang-compiler 2026.1.1+ds-0ubuntu1`、`spirv-tools 2026.1-1`。

---

## 3. GCC 16.2 源码安装（迁移的关键前置）

### 3.1 为什么系统自带的 g++-16 不行

Ubuntu 26.04 的 `g++-16` 是 **16.0.1 20260322 的 trunk 实验快照**，不是 16.x 稳定版。
本工程是 C++26 模块工程（`import std` + `-fmodules-ts`），实际报错为：

```text
error: conflicting imported declaration '__mbstate_t'
error: conflicting imported declaration 'pthread_mutex_t'
error: conflicting imported declaration 'std::fpos<...>'
```

触发条件是“模块全局片段里的文本 C/C++ 头”与编译好的 `std` 模块对同一实体给出
不一致的声明。工程里 `quickjs.h`、`freetype`、`stb_image.h`、`<string>`/`<vector>`
等都会撞上。16.0.1 的 `std` 模块实现处于半成品状态，这些冲突无法靠业务代码
可靠规避（改头文件顺序、加宏只会把冲突挪到另一个模块）。

同一份代码在 Windows/MinGW + GCC 16.2 上是正常的，原因不是“Windows 宽容”，
而是**同一 GCC 版本在不同目标上的 C 库头与 `std` 模块内容不同**：

- Windows 侧是 mingw-w64 CRT 头，Linux 侧是 glibc + libstdc++ 头；
- 模块全局片段引入的文本声明集合不同，与 `std` 模块 BMI 的交叉点也不同；
- 因此“GCC 大版本相同”不代表模块行为相同，**发行版快照版本同样要一致对待**。

### 3.2 安装步骤

源码包按用户要求放在 `~/package`，目录名与 build 目录可区分：

```bash
mkdir -p ~/package
cd ~/package
# 将 gcc-16.2.0.tar.xz 下载/拷贝到 ~/package
tar xf gcc-16.2.0.tar.xz
mv gcc-16.2.0 gcc-16.2.0-source
mkdir -p gcc-16.2.0-build
cd gcc-16.2.0-build

../gcc-16.2.0-source/configure \
  --prefix="$HOME/.local/gcc-16.2" \
  --enable-languages=c,c++ \
  --disable-multilib \
  --disable-bootstrap \
  --with-system-zlib \
  --enable-checking=release

make -j"$(nproc)"
make install
```

本机 `config.status` 记录的实际配置：

```text
--prefix=/home/yanglp/.local/gcc-16.2
--enable-languages=c,c++,lto
--disable-multilib --disable-bootstrap
--with-system-zlib --enable-checking=release
```

使用：

```bash
export PATH="$HOME/.local/gcc-16.2/bin:$PATH"
g++ --version    # g++ (GCC) 16.2.0
```

> 构建时间取决于核数；`--disable-bootstrap` 已省掉三阶段自举。

### 3.3 运行时库路径（必须）

GCC 16.2 的程序需要 `GLIBCXX_3.4.36`，系统 GCC 15.2 的 `libstdc++.so.6` 没有该符号
版本，直接运行会报：

```text
./example: /usr/lib/x86_64-linux-gnu/libstdc++.so.6: version `GLIBCXX_3.4.36' not found
```

解决（写进 shell 配置或每次构建/运行前 export）：

```bash
export LD_LIBRARY_PATH="$HOME/.local/gcc-16.2/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
```

GCC 16.2 安装目录约 1.9 GiB；`libstdc++.so.6.0.36` 位于 `~/.local/gcc-16.2/lib64/`。

---

## 4. 代码迁移点

### 4.1 平台窗口：新增原生 Wayland 后端

| 文件 | 变更 |
|---|---|
| `modules/platform/window.cppm` | 新增 `PlatformWindow::GetPhysicalSize`（默认回退逻辑尺寸） |
| `modules/platform/window_wayland.cppm` | `PlatformWindowWayland` 接口：生命周期/输入/尺寸/原生 `wl_surface*`；`SetDragRegions` 自绘标题栏拖拽区 |
| `src/platform/window_wayland.cpp` | 约 800 行实现：`libdecor-0` 核心 + `wl_display`/`wl_registry`/`wl_compositor`/`wl_seat`/`wl_pointer`/`wl_keyboard`/`wl_output` |
| `modules/platform/window_win32.cppm`、`src/platform/window_win32.cpp` | 同步实现 `GetPhysicalSize`（物理客户区原值） |
| `test/example.cpp` | Linux 分支构造 `PlatformWindowWayland` |

Wayland 实现要点：

- **窗口（统一无边框）**：`libdecor_decorate` 创建 xdg_surface/xdg_toplevel，
  `libdecor_frame_set_visibility(false)` 不画装饰；标题栏由应用自绘
  （`test/ui/frameless.js` 为示例）。`libdecor_frame_set_title/app_id` 设置
  标题与 app_id；configure 回调里 `libdecor_frame_commit` 应用 content 尺寸
  并 ack；`frame_close` 转 `WindowClose` 事件。
- **窗口交互（对齐 win32 frameless）**：
  - `SetDragRegions` 命中 + 左键按下 → `libdecor_frame_move`；先等指针移动
    超过 4 逻辑 px 再启动合成器 move，保留 400ms 内二次按下 → 最大化/还原；
  - 边缘 6 逻辑 px（四角优先）→ `libdecor_frame_resize`，缩放带优先于拖拽区；
  - 最小化/最大化/还原 → `libdecor_frame_set_minimized/set_maximized/unset_maximized`；
  - `SetResizable(false)` → 取消 `LIBDECOR_ACTION_RESIZE` 并把 min/max content
    size 锁到当前尺寸。
- **尺寸**：libdecor configure 给逻辑尺寸，乘 `wl_output.scale` 得物理尺寸；
  `GetSize` 按 `PlatformWindow` 契约返回逻辑尺寸（物理 ÷ S₀），
  `GetPhysicalSize` 返回物理客户区（swapchain 口径）。
- **输入**：`wl_pointer`（enter/leave/motion/button/axis/axis_discrete）与
  `wl_keyboard`（keymap/enter/leave/key/modifiers/repeat）转成既有 `RawEvent`；
  evdev 键码映射到 Win32 VK（Esc=27、Tab=9、方向键 37..40），文本按 US 布局表
  产 ASCII 码点。
- **事件泵**：`wl_display_prepare_read` + `poll` + `wl_display_read_events` +
  `wl_display_dispatch_pending`，末尾补 `libdecor_dispatch(0)`；与渲染线程/UI
  线程的既有节奏兼容。拖动缩放的 configure 会连发多条，后端只把最新尺寸
  合并成一条 `WindowResize`（`flushResizeEvent`）交给上层。
- **缩放延迟**：Wayland 无 Win32 的模态消息循环，不需要在事件回调里同步
  渲染。`PlatformWindow::NeedsSyncResizeRender()` 在 Wayland 返回 false，
  `KwikRuntime::handleResize` 只挂 pending/脏标记，由主循环随后的 tick 合并
  渲染最新尺寸——避免逐条 configure 重建 swapchain 造成队列积压（缩放发钝）。
  Win32 保持同步渲染（模态循环吞掉主循环 tick）。
- **呈现**：`GetNativeHandle()` 返回 `wl_surface*`，由 Vulkan 建
  `VK_KHR_wayland_surface`；`LockBackBuffer` 返回 false（无软件位图路径）。

### 4.2 Vulkan：Wayland surface 与 swapchain

| 文件 | 变更 |
|---|---|
| `modules/render/vulkan/vulkan_context.cppm` | `initialize` 增加 `width/height`；Wayland 平台类型不再泄漏；present 信号量按 SC 图像 |
| `src/render/vulkan/vulkan_context.cpp` | Linux 下 `vulkan_wayland.h` + `VkWaylandSurfaceCreateInfoKHR`；extent 兜底；每图 present 信号量 |
| `modules/render/backend.cppm`、`vulkan_backend.cppm`、`src/render/vulkan/vulkan_backend.cpp` | `RenderBackend::initialize` 增加 `width/height` 并透传 |
| `src/render/render_thread.cpp` | `initBackend` 调 `window_.GetPhysicalSize()` 传入 |

两个关键修复：

1. **`currentExtent` 未定义时的初始 extent**
   Wayland 的 `VkSurfaceCapabilitiesKHR.currentExtent` 常返回
   `{UINT32_MAX, UINT32_MAX}`（由 swapchain 决定）。原实现退回内部默认
   `800×600`，窗口实际 1751×1094 时验证层报：

   ```text
   vkCmdBeginRenderPass(): renderArea offset.x (1137) + extent.width (1)
   is greater than framebuffer width (800)
   ```

   现在 `RenderThread::initBackend` 把窗口物理尺寸传给
   `VulkanContext::initialize`，`createSwapchain` 在 `currentExtent` 未定义时
   用它（经 `min/maxImageExtent` clamp）作为初始 extent。
   `resize()` 对未定义 currentExtent 的“原地重建”调用（0×0）也改为沿用当前
   extent，避免被 clamp 成 1×1。

   同一个坑还影响最大化/手动缩放：`resize()` 虽然算出了目标尺寸，但
   `createSwapchain()` 在 currentExtent undefined 时只能 clamp 现有
   `swapchainExtent_`。必须在调用前把目标值写回该成员，否则 surface 变大、
   buffer 仍是旧尺寸——表现就是最大化后内容贴在窗口左上角（实测
   1751×1094 → 2807×1446 时 swapchain 仍重建为 1751×1094）。修复后
   最大化/还原/手动缩放均按新尺寸重建。

2. **present 信号量按图像分配**
   原来 `renderFinishedSemaphores_` 按帧槽（3 个）分配，`vkQueuePresentKHR`
   wait 的信号量可能在上一轮 present 尚未完成时被下一次 submit 重新 signal，
   验证层报 VUID `vkQueueSubmit-pSignalSemaphores-00067`。Windows 默认 FIFO
   不常暴露，Wayland/lavapipe 选 MAILBOX 后必现。现在：

   - `imageAvailableSemaphores_` / `inFlightFences_`：仍按 `MAX_FRAMES_IN_FLIGHT`；
   - `renderFinishedSemaphores_`：**一张 swapchain 图像一个**，以
     `currentImageIndex_` 索引；链重建后同步重建该数组。

### 4.3 构建系统

> 路径口径：本节写于 0.2.13（packages/ 化前）。`cmake/modules/<X>.cmake`
> 现对应 `packages/<域>/CMakeLists.txt`（Platform→packages/platform、
> Render→packages/render、Core→packages/core，Shaders.cmake 随 render 包）。

| 文件 | 变更 |
|---|---|
| `cmake/modules/Platform.cmake` | wayland 分支：`pkg-config` 找 `wayland-client` / `libdecor-0`（核心）；不再生成 xdg-shell 协议代码 |
| `cmake/modules/Render.cmake` | wayland 后端时给 `kwik_render` 链 `PkgConfig::WAYLAND_CLIENT`（Vulkan WSI 需要 `wl_proxy_get_display`） |
| `CMakeLists.txt` | `-static` / `--allow-multiple-definition` 限定 `$<PLATFORM_ID:Windows>`；Linux 静态链 `libvulkan.so` 会失败 |
| `cmake/modules/Shaders.cmake` | `mesh_tex_shaders.h` 命令补 `DEPENDS mesh_shaders.h`，修并行构建读 `.spv` 的竞态 |
| `test/CMakeLists.txt` | `js_tests` 设 `WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}`（字体按 `resources/fonts` 相对路径加载） |
| `.gitignore` | 增加 `build-linux`、`build-linux-gcc162` |

Wayland 平台接线（`cmake/modules/Platform.cmake`）：

```cmake
find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(LIBDECOR REQUIRED IMPORTED_TARGET libdecor-0)
set(KWIK_PLATFORM_LIBS PkgConfig::WAYLAND_CLIENT PkgConfig::LIBDECOR)
```

这里经历了一次方案切换，记录如下：

- 早期实现用 `wayland-protocols` 的 `stable/xdg-shell/xdg-shell.xml` +
  `wayland-scanner client-header/private-code` 在构建期生成 xdg-shell 客户端代码
  （生成物只进构建树、不入库）。
- 改为“统一无边框 + 自绘标题栏”后，`xdg_surface`/`xdg_toplevel` 生命周期与
  move/resize/minimize/maximize 交给 **libdecor-0 核心**；生成代码与
  `wayland-protocols`/`wayland-scanner` 依赖一并移除，现在构建只需
  `libdecor-0-dev` 与 `libwayland-dev`。
- 只链接核心库 `-ldecor-0`；GTK/Cairo 装饰插件是运行时可选依赖，本项目不加载。
  `forceCoreOnlyPluginDir()` 在 `libdecor_new` 之前把 `LIBDECOR_PLUGIN_DIR`
  指向一个空目录（用户显式设置时尊重其选择），libdecor 回退到内置
  no-decoration 实现；stderr 会打印一行
  `No plugins found, falling back on no decorations`，属预期。这样即使系统装了
  `libdecor-0-plugin-1-gtk`，也不会被 dlopen。
- 为什么不用 `xdg-decoration` 请求 SSD：GNOME/Mutter 不实现该协议，裸
  `xdg_toplevel` 在 GNOME 下没有标题栏；libdecor 核心只提供窗口交互能力，
  不画像素，所以标题栏必须由应用自绘。

`Render.cmake` 仍需给 `kwik_render` 链 `PkgConfig::WAYLAND_CLIENT`，因为
`VkWaylandSurfaceCreateInfoKHR` 的 display 取自 `wl_proxy_get_display`。

### 4.4 POSIX 内存对齐

`src/render/video_stream.cpp` 的 `MemoryBlock` 在 Windows 用 `VirtualAlloc`（天然
64KiB 分配粒度）；Linux `mmap` 只保证页对齐（4KiB）。零拷贝视频导入要求 64KiB
对齐，因此改为：

- 多映射 `kAlignment` 字节；
- 手工把 `data_` 上取整到 64KiB；
- 析构用原始基址/总长 `munmap`（新增 `mapping_` / `mappingSize_` 字段）。

lavapipe 实际报告 `host memory import ... align 4096`，但接口契约按 64KiB 保持，
便于以后换真实 GPU。

### 4.5 空闲事件驱动（0.2.13 增补）

设计动机与协议细节见 §6.5；代码落点：

| 文件 | 变更 |
|---|---|
| `modules/core/wakeup.cppm`、`src/core/wakeup.cpp` | 新增 `WakeupEvent`：Linux eventfd（EFD_NONBLOCK/CLOEXEC），其余平台 no-op |
| `modules/core/task_queue.cppm` | `post()` 锁外 `signal()`；暴露 `wakeup()` |
| `modules/core/timer.cppm` | `CoreTimer::nextDelayMs()` |
| `modules/engine/channel.cppm`、`src/engine/channel.cpp` | `nextTimerDelayMs()`（拷贝队列跳过已取消项，只读） |
| `modules/event/event.cppm`、`src/event/event.cpp` | 长按截止：`GestureRecognizer::nextDelayMs` / `EventRouter::nextDelayMs` |
| `modules/animation/animation_engine.cppm`、`src/animation/animation_engine.cpp` | `nextDelayMs(realtimeSec)`（Running=0 / Pending=delay 剩余） |
| `modules/app/kwik_runtime.cppm`、`src/app/kwik_runtime.cpp` | `nextWakeupMs()` 汇总以上全部截止 |
| `modules/platform/window.cppm` | `BeginBlockingPoll` / `FinishBlockingPoll`（默认不参与） |
| `modules/platform/window_wayland.cppm`、`src/platform/window_wayland.cpp` | `prepare_read` 读协调 + `PollEvents` 末尾 `wl_display_flush` |
| `src/app/application.cpp` | POSIX 主循环：全部窗口 fd + 唤醒 fd `poll()`；Windows 分支保持原轮询 |
| `modules/render/command_queue.cppm`、`src/render/command_queue.cpp` | `wakeSeq_` 唤醒序号（提交/停止共用） |
| `src/render/render_thread.cpp` | `acquire(true)` 阻塞等待 |
| `test/unit/core_tests.cpp` | `test_command_queue_wake_protocol`（提交唤醒 + 仅 wake 返回 false） |
| `test/CMakeLists.txt` | `vk_smoke_linux` 守卫收紧（wayland 平台 + Vulkan 后端） |

---

## 5. 配置、构建与运行

### 5.1 配置

```bash
cd /path/to/kwik-ui

export PATH="$HOME/.local/gcc-16.2/bin:$HOME/.local/bin:$PATH"
export LD_LIBRARY_PATH="$HOME/.local/gcc-16.2/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

cmake -S . -B build-linux-gcc162 -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_COMPILER="$HOME/.local/gcc-16.2/bin/gcc" \
  -DCMAKE_CXX_COMPILER="$HOME/.local/gcc-16.2/bin/g++" \
  -DKWIK_PLATFORM_BACKEND=wayland \
  -DKWIK_ENABLE_VIDEO=ON \
  -DKWIK_VIDEO_FFMPEG=OFF
```

说明：

- `KWIK_PLATFORM_BACKEND=wayland` 是显式选择；`auto` 在 Linux 下会按探测顺序尝试。
- `KWIK_ENABLE_VIDEO=ON` + `KWIK_VIDEO_FFMPEG=OFF`：FFmpeg 预编译包只随 Windows
  提供，Linux 用 Null player，保证 `video_stream`/`video_media` 示例可构建可跑
  （不解码真实媒体）。
- 顶层要求 CMake ≥ 4.3.2；CMake 4.3 的 `CMAKE_EXPERIMENTAL_CXX_IMPORT_STD`
  才支持 `import std` 的标准库模块自动构建。

### 5.2 构建

```bash
cmake --build build-linux-gcc162 -j"$(nproc)"
```

产物（`build-linux-gcc162/test/`）：

```text
example           # 示例入口（./example <demo 名>，见 §5.3）
kwik_unit_tests   # 纯逻辑单测（含渲染队列唤醒协议回归锁）
kwik_js_tests     # headless JS 桥接行为锁
vk_smoke_linux    # 裸 Vulkan 内存探针（不链接 kwik，§6.4）
chart_hit_probe / path_fill_probe / sector_fill_probe / shaper_probe  # 几何/文本探针
build-linux-gcc162/generated/   # 着色器 SPIR-V 与生成的头（mesh_shaders.h 等）
```

> 注：`generated/wayland/` 是早期 wayland-scanner 方案的残留，现构建已不再生成
> （xdg-shell 生命周期由 libdecor 管理）；全新构建目录不会有该子目录。

### 5.3 运行

```bash
export LD_LIBRARY_PATH="$HOME/.local/gcc-16.2/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cd build-linux-gcc162/test
./example view
```

> 缺 `LD_LIBRARY_PATH` 会报 `version 'GLIBCXX_3.4.36' not found`（§8 第一条）。
> `./example` 不带参数 = `test/ui/example.js`。

常用示例名（完整映射见 `test/example.cpp` 的 `resolveJsPath`，脚本在 `test/ui/`）：

| 类别 | 示例名 |
|---|---|
| 基础 2D | `view` `text` `flex` `grid` `stack` `gradient` `line` `g2d` |
| 组件 | `button` `checkbox` `radiobutton` `slider` `switch` `progress` `spinner` `input` `textarea` `richtext` `dropdown` `table` `tabs` `datepicker` `spinbox` `gauge` `progressring` `expansion` `treemenu` `lazylist` `scrollview` |
| 动效/主题 | `animation` `transition` `rotate` `theme` `glass` `frameless`（自绘标题栏） |
| 图形/图表 | `g3d`（3D depth 路径） `chart` |
| 视频 | `video` `video_stream`（C++ 推流） `video_media`（Null player） |
| 定时/通道 | `timer` `channel` `bench` `scope_bench` |
| 多窗口 | `dual`（=layer，主窗 layer + 副窗 glass） |
| 文档站 | `docs`（组件文档站，`test/docsite/js/main.js`） |

示例帧数自动退出（冒烟）用 `KWIK_SMOKE_FRAMES=N`；交互测试直接运行即可。

需要强制软件 Vulkan 时：

```bash
VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json ./example view
```

> 本机只有 lavapipe ICD，默认即是软渲染；显式指定用于机器上存在多 ICD 的场景。

### 5.4 冒烟与单测

```bash
cd build-linux-gcc162/test

# 正常模式（40 帧自动退出，扫描 [Error]/DEVICE_LOST）
python3 ../../test/tools/smoke.py

# Vulkan 验证层模式
python3 ../../test/tools/smoke.py --validation

# 单测
cd .. && ctest --output-on-failure
```

`smoke.py` 通过环境变量驱动：`KWIK_SMOKE_FRAMES`（帧数）、`KWIK_VALIDATION`
（1/0 强制开关验证层）、`KWIK_SMOKE_OFFSCREEN`（不弹窗）。冒烟必须在
`build-linux-gcc162/test` 下执行（`./example` 相对路径与资源目录约定）。
`ctest` 与 `example` 一样依赖 GCC 16.2 运行时（`GLIBCXX_3.4.36`）——在已
export `LD_LIBRARY_PATH` 的同一 shell 内执行（§5.3 ①）。

---

## 6. 实际验证结果

### 6.1 构建

- GCC 16.2.0 + CMake 4.3.2 + Ninja，全量构建通过，无新增告警门禁失败。
- 过程中修复的构建错误：
  - Linux `-static` 导致 `attempted static link of dynamic object libvulkan.so`；
  - 着色器并行构建竞态（`mesh_tex.frag.spv` 先于 `mesh.vert.spv`）；
  - 单测 mock `CountingBackend::initialize` 签名随接口扩展同步；
  - `js_tests` 字体相对路径需要仓库根为工作目录。

### 6.2 窗口与渲染

- GNOME Wayland 会话下窗口可见、可交互（用户现场确认）。
- 启动日志（lavapipe，Debug）：

  ```text
  [startup] ctx.createInstance    = 55 ms
  [startup] ctx.pickPhysicalDevice = 65 ms
  [startup] host memory import (zero-copy video) = on, align 4096
  ```

- 验证层曾报的两类错误均已消除：
  - `renderArea ... greater than framebuffer width (800)` → 物理尺寸初始 extent；
  - `VUID-vkQueueSubmit-pSignalSemaphores-00067` → 每图像 present 信号量。

### 6.3 门禁

```text
===== smoke: 44/44 passed =====          # 普通模式
===== smoke: 44/44 passed =====          # --validation
100% tests passed, 0 tests failed out of 5   # ctest
```

示例集覆盖 2D（view/gradient/text/组件族/glass/chart）、3D（g3d depth 路径）、
视频流（video_stream/video_media）与 docs/example。改用 libdecor 无边框实现后
以上门禁已复跑，结果不变；`./example frameless`（自绘标题栏 + 拖拽区）20 帧
运行 `errors=0`。0.2.13 空闲事件驱动主循环落地后两组冒烟与 ctest 再次复跑，
结果仍为 44/44 + 5/5（阻塞主循环未影响任何示例）。

### 6.4 内存基线

Linux/Wayland 侧首份基线（`vk_smoke_linux` 分阶段 RSS + example 峰值/稳态）：

[内存基线-2026-12-02-Wayland-lavapipe.md](内存基线-2026-12-02-Wayland-lavapipe.md)

- 裸 Vulkan 地板 **73.7M**（其中 file-backed llvmpipe/LLVM 61.1M），
  1751×1094 与 2807×1446 差异 <0.1M——分辨率基本不动；
- view 稳态 **107.6M**（Debug，`VmRSS`）：裸地板 + 引擎地板 33.3M（字体/QuickJS/管线）
  + view 内容 0.6M；其中私有匿名 `RssAnon` 仅 **23.2M**，其余为
  llvmpipe/LLVM/字体的文件映射与 WSI shmem（与 Windows 私有工作集口径不可直接横比）；
- 窗口+surface（Wayland + libdecor 核心）增量 ≈ 0，框架侧无额外固定开销。

测量工具：`test/vk_smoke_linux`（不链接 kwik，与 Win32 `vk_smoke` 同口径）。

### 6.5 空闲 CPU：事件驱动主循环

0.2.12 的主循环是 250Hz 轮询（静止时 `sleep 4ms`），渲染线程又以 1ms 轮询
`CommandQueue`，`top` 单核实测约 5%。0.2.13 改为事件驱动：

- **跨线程唤醒**：`TaskQueue` 新增 Linux eventfd（`WakeupEvent`），worker
  `post()` 在锁外 `signal()`；eventfd 计数合并多次投递，不丢唤醒。
- **窗口事件**：主循环 `poll()` 全部窗口 fd + 唤醒 fd（同时修正此前只泵
  首窗口的问题）。阻塞前经 `BeginBlockingPoll` 做 `prepare_read` 读协调
  （libwayland 单读者协议）：持读权才允许无限阻塞；渲染线程 Vulkan WSI
  在读时让出、退回 4ms 短等待，防止 WSI 读走的主队列事件滞留到下次输入。
- **出站请求 flush**：`PollEvents` 末尾补 `wl_display_flush`——dispatch
  产生的请求（ack_configure / frame_commit / move / resize / set_maximized）
  随发随清；旧 4ms 轮询的周期性 flush 曾兜住此处，改阻塞后不补会导致
  双击标题栏最大化、拖拽启动卡到下一次输入才生效。
- **超时**：`KwikRuntime::nextWakeupMs()` 聚合脏帧/rAF/布局/resize（0ms）、
  长按剩余（600ms）、`CoreTimer`、`Channel` 定时器、动画（Running=0 /
  Pending=delay 剩余）与 HMR 轮询（300ms）；全部无截止时 `timeout=-1`。
- **错误处理**：poll 报告 `POLLERR/HUP`（合成器断开）记日志退出主循环。
- **渲染线程**：`CommandQueue` 增加独立唤醒序号 `wakeSeq_`，`submit()` 与
  `wake()` 都递增并 notify，渲染线程改 `acquire(true)` 阻塞等待。旧实现用
  `writeIdx_` 当等待字，`stop()` 只改 `stopping_`，notify 落在检查与 wait
  之间会永久丢唤醒（Windows `WaitOnAddress` 历史问题）；独立序号同时解决
  停止唤醒和“唤醒被误当帧”。

实测（VMware / lavapipe / Debug，`/proc/<pid>/stat` 的 utime+stime；稳态均在
启动动画结束后测量）：

| 场景 | 改造前 | 改造后 |
|---|---|---|
| view 空闲 10s（整进程） | ~5%（主循环 4ms + 渲染线程 1ms 轮询） | 2 tick / **0.20%**（残差为 HMR 300ms 唤醒） |
| dual 稳态 10s（双窗口，14–24s） | 同上 | 1 tick / **0.10%** |

> 注意 `dual` 的 glass 副窗有启动动画（前 ~12s 以几十 FPS 渲染属正常业务负载），
> 空闲数字要在动画结束后取窗口。

主线程 `wchan=poll_schedule_timeout`、渲染线程 `wchan=futex_do_wait`，退出
均干净（无 join 挂起）。冒烟模式保留 4ms 超时上限，`KWIK_SMOKE_FRAMES`
仍按帧计数退出；Windows 消息循环因无统一 fd，保持 PeekMessage + 4ms 轮询。

---

## 7. 已知限制（首版 Wayland 接线）

- **客户端光标**：已接 `wp_cursor_shape_v1`（枚举光标，无需光标主题文件）；
  悬停形状由 `SetCursorShape` 下发，窗口 6px 边缘带显示对应 resize 光标；
  合成器缺该扩展时回落默认箭头。
- **系统输入法**：已接 `zwp_text_input_v3`（enable/surrounding_text/content_type/
  cursor_rectangle/commit；`commit_string`/`delete_surrounding_text` 在 `done` 时
  结算并回送全文与选区）；候选窗经 `set_cursor_rectangle` 跟随光标；preedit
  不内联绘制（由合成器/IBus 候选窗显示）；缺该扩展时回落应用内 Keyboard。
- **崩溃日志与字体**：`install_crash_reporter` 在 Linux 捕获致命信号写
  `crashes/kwik_YYYYMMDD_HHMMSS.log`（UTC，含信号/地址/pid/tid/回溯）后按原信号
  退出并保留系统 core dump（`KWIK_CRASH_TEST=1` 可自检）；系统默认/emoji 字体按
  平台多候选查找（Linux 系统 Noto CJK / NotoColorEmoji 优先，缺失回落自带字体）。
- **剪贴板**：已接 `wl_data_device_manager` 核心协议（文本 + 自定义格式 mime；
  读写经 `wl_data_source`/`wl_data_offer` + pipe）；`set_selection` 需最近输入
  serial，未收到输入前 `Set` 返回 false；未接 drag-and-drop。
- **统一无边框**：`Normal` / `Borderless` / `Transparent` 在 Wayland 上都按
  无边框处理，不显示系统标题栏；标题栏必须由应用自绘（`test/ui/frameless.js`
  是完整示例）。libdecor 只提供 move/resize/min/max 交互，不画像素。
- **自绘标题栏交互**：`SetDragRegions` 命中后拖动窗口（4px 阈值后启动合成器
  move，400ms 内二次按下切最大化/还原）；边缘 6px 触发缩放，缩放带优先于
  拖拽区。拖拽区坐标是逻辑窗口坐标，窗口尺寸变化后需重新声明（与 win32
  契约一致）。
- **键盘重复**：未接 `wl_keyboard.repeat_info` 的定时重复，长按由应用层处理。
- **缩放**：已接 `wp_fractional_scale_v1` + `wp_viewporter`（preferred_scale
  1/120 单位，物理像素按 `round(逻辑 × S)`，buffer_scale 固定 1、viewport
  destination = 逻辑尺寸）；合成器缺该扩展时回退 `wl_output.scale` 整数倍。
- **视频解码**：Linux 下 `KWIK_VIDEO_FFMPEG=OFF`，`video_*` 示例走 Null player，
  不验证真实解码链路。
- **性能**：lavapipe 为 CPU 光栅化，加上验证层开销，帧率不代表真实 GPU；
  本迁移目标是“能跑、能验证”，不是性能基线。
- **运行时依赖**：二进制需要 GCC 16.2 的 `libstdc++.so.6`（`GLIBCXX_3.4.36`），
  未做 rpath，需 `LD_LIBRARY_PATH`。

---

## 8. 故障排查

| 现象 | 原因 | 处理 |
|---|---|---|
| `version 'GLIBCXX_3.4.36' not found` | 用了系统 GCC 15.2 的 libstdc++ | `export LD_LIBRARY_PATH=$HOME/.local/gcc-16.2/lib64:$LD_LIBRARY_PATH` |
| `conflicting imported declaration ...` | Ubuntu `g++-16` 16.0.1 trunk 快照的 `std` 模块缺陷 | 换官方 GCC 16.2（本文 §3） |
| CMake 配置报最低版本不足 | apt 只有 4.2.3 | pip 安装 4.3.2（§2.2） |
| `attempted static link of dynamic object libvulkan.so` | `-static` 误用于 Linux | 链接选项限定 Windows（已修） |
| `renderArea ... framebuffer width (800)` | Wayland `currentExtent` undefined，退回 800×600 | 传窗口物理尺寸作初始 extent（已修） |
| `VUID-vkQueueSubmit-pSignalSemaphores-00067` | present 信号量按帧槽复用 | 每 swapchain 图像一个信号量（已修） |
| `failed to connect to Wayland display` | 不在 Wayland 会话 / 环境变量缺失 | 确认 `WAYLAND_DISPLAY`、`XDG_RUNTIME_DIR`；X11 会话需改用 x11 后端 |
| `No plugins found, falling back on no decorations` | 统一无边框实现主动屏蔽 libdecor 装饰插件 | 预期日志，不是错误；窗口按无边框 + 自绘标题栏工作 |
| 链接报 `undefined reference to libdecor_*` | 缺 `libdecor-0-dev` | `sudo apt install libdecor-0-dev`（本项目只依赖核心库） |
| 自绘标题栏拖不动/缩放不了 | 未调用 `SetDragRegions`，或区域未覆盖标题栏 | 在 JS 里声明拖拽区（逻辑坐标）；窗口 resize 后重新声明 |
| `error while loading shared libraries: libslang-compiler.so.0` | 直接跑了解包目录的 `slangc` | 用 `~/.local/bin/slangc` wrapper（§2.3） |
| 着色器构建偶发 `mesh_tex.frag.spv` 不存在 | 并行构建缺少 `mesh_shaders.h` 依赖 | 已补 `DEPENDS`（CMake 重新生成即生效） |
| 验证层日志刷屏 | `KWIK_VALIDATION=1` 或编译期 `KWIK_ENABLE_VALIDATION=ON` | 运行前设 `KWIK_VALIDATION=0`，或配置时不开该选项 |

---

## 9. 清理与回滚

- 只回滚构建：`rm -rf build-linux-gcc162`。
- 回滚代码：迁移改动均在 Git 工作区，未提交；按文件 `git restore` 即可。
- GCC 16.2、CMake、Slang 均为用户目录安装，不影响系统：
  - `~/.local/gcc-16.2`（约 1.9 GiB）
  - `~/.local/lib/python3.14/site-packages/cmake`
  - `~/.local/kwik-deps` + `~/.local/bin/slangc`
- apt 安装的 Vulkan/Wayland 开发包为系统级，若需回滚用 `apt remove`（需 sudo）。

---

## 10. 变更文件清单

0.2.12（迁移）与 0.2.13（空闲事件驱动）的累计工作区变更：

```text
.gitignore
CMakeLists.txt
cmake/modules/Core.cmake               # wakeup 模块/源接线（0.2.13）
cmake/modules/Platform.cmake
cmake/modules/Render.cmake
cmake/modules/Shaders.cmake
docs/CHANGELOG.md
docs/VMware-Ubuntu26-Wayland-lavapipe迁移.md
docs/内存基线-2026-12-30.md
docs/内存基线-2026-12-02-Wayland-lavapipe.md
modules/animation/animation_engine.cppm
modules/app/kwik_runtime.cppm
modules/core/task_queue.cppm
modules/core/timer.cppm
modules/core/wakeup.cppm               # 新增（0.2.13）
modules/engine/channel.cppm
modules/event/event.cppm
modules/platform/window.cppm
modules/platform/window_wayland.cppm
modules/platform/window_win32.cppm
modules/render/backend.cppm
modules/render/command_queue.cppm
modules/render/video_stream.cppm
modules/render/vulkan/vulkan_backend.cppm
modules/render/vulkan/vulkan_context.cppm
src/animation/animation_engine.cpp
src/app/application.cpp
src/app/kwik_runtime.cpp
src/core/wakeup.cpp                    # 新增（0.2.13）
src/engine/channel.cpp
src/event/event.cpp
src/platform/window_wayland.cpp
src/platform/window_win32.cpp
src/render/command_queue.cpp
src/render/render_thread.cpp
src/render/video_stream.cpp
src/render/vulkan/vulkan_backend.cpp
src/render/vulkan/vulkan_context.cpp
test/CMakeLists.txt
test/example.cpp
test/unit/core_tests.cpp
test/vk_smoke_linux.cpp                # 新增（0.2.12）
```
