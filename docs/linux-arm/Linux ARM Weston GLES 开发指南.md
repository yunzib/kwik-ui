# KwiK UI Linux ARM Weston GLES 3.0 开发指南

> 文档导航：[docs/README.md](../README.md) · [平台与后端支持矩阵](../平台与后端支持矩阵.md) · [Linux ARM 开发指南](Linux%20ARM%20开发指南.md)
>
> 适用组合：**Buildroot Weston（Wayland 客户端）+ OpenGL ES 3.0（vendor libmali）**
> 参考设备：RK3566 泰山派（Buildroot 2024.02 / kernel 6.1.141 / Weston 14.0.2 / DSI-1 480×800@60）
> 其他组合：[Weston Vulkan](Linux%20ARM%20Weston%20Vulkan%20开发指南.md) ·
> [DRM Vulkan](Linux%20ARM%20DRM%20Vulkan%20开发指南.md) · [DRM GLES](Linux%20ARM%20DRM%20GLES%20开发指南.md)

## 1. 适用场景与前置条件

适用于设备已有 Weston 桌面、BSP 提供 kbase 内核与 vendor libmali 的场景。与 Vulkan 路线相比：

- **不需要** Vulkan 头、`libvulkan.so.1`、PanVK ICD、slangc、Mesa、libdrm；
- 需要 `wayland-client`、`libdecor-0`（Wayland 窗口硬依赖）；
- 运行时需要 `/dev/mali0`（kbase 内核）与 vendor libmali 提供的
  `libEGL.so.1`、`libGLESv2.so.2`（本机 `/usr/lib/libmali.so.1.9.0` 提供）；
- GLES 基线为 3.0（ESSL 300 预生成着色器）；实际 vendor libmali 可运行 GLES 3.2。

### 1.1 Buildroot sysroot 准备

Wayland 后端需要 sysroot 中已有 `wayland-client` 与 `libdecor-0`：

```sh
cd ~/rk3566/SDK
OUT=$(readlink -f buildroot/output/latest)
S=$OUT/host/aarch64-buildroot-linux-gnu/sysroot

ls $S/usr/lib/pkgconfig/wayland-client.pc
ls $S/usr/lib/pkgconfig/libdecor-0.pc
ls $S/usr/include/libdecor-0/libdecor.h
```

若缺少 `libdecor-0`（旧基线默认未启用），在 Buildroot 启用
`BR2_PACKAGE_LIBDECOR=y` 并重编 `libdecor`（推荐用 `./build.sh buildroot-config`
自动回写 defconfig；也可参考 [Weston Vulkan 开发指南 §1.3](Linux%20ARM%20Weston%20Vulkan%20开发指南.md)）。
测试阶段也可把 `libdecor-0.so.0*` 临时放到设备 `/root/kwik-gles/lib/`，运行时用
`LD_LIBRARY_PATH` 加载。

> 当前基线固件可能没有 `libvulkan.so.1`，这正是选择本 GLES 路线的原因；
> 本路线完全不加载 libvulkan。

## 2. 构建 SDK 与示例

### 2.1 构建 GLES SDK（WSL，仓库根）

```sh
cmake --preset linux-aarch64-gles
cmake --build build-aarch64-gles -j"$(nproc)"
cmake --install build-aarch64-gles      # → build-aarch64-gles/install
```

预设等价于：

```text
KWIK_PLATFORM_BACKEND=wayland
KWIK_RENDER_VULKAN=OFF
KWIK_RENDER_GLES=ON
KWIK_BUILD_STD=cxx17
```

GLES-only 构建不执行 Vulkan 头/slangc 校验；首次构建后三方库产物留在当前构建目录，
后续 reconfigure/新示例复用，除非 `-DKWIK_FORCE_REBUILD_THIRDPARTY=ON`。

### 2.2 构建独立示例

```sh
cd examples/external-linux-arm-gles
cmake -B build-aarch64-gles -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake \
  -DKWIK_AARCH64_SDK="$HOME/rk3566/SDK"
cmake --build build-aarch64-gles -j"$(nproc)"
```

产物：`build-aarch64-gles/kwik-demo-linux-arm-gles`（aarch64 ELF）。
示例显式指定 `cfg.backend = BackendType::OpenGLES`（不做自动探测/回退），
界面与资源加载见 [`examples/external-linux-arm-gles/README.md`](../../examples/external-linux-arm-gles/README.md)。

## 3. 部署与运行

### 3.1 部署

```sh
# 主机侧
scp examples/external-linux-arm-gles/build-aarch64-gles/kwik-demo-linux-arm-gles root@<设备>:/root/kwik-gles/
scp examples/external-linux-arm-gles/ui.js examples/external-linux-arm-gles/comprehensive.js root@<设备>:/root/kwik-gles/
scp -r resources/fonts root@<设备>:/root/kwik-gles/   # 只需 NotoSansSC-Regular.ttf
# 若 libdecor 尚未进固件
scp <buildroot>/target/usr/lib/libdecor-0.so* root@<设备>:/root/kwik-gles/lib/
```

### 3.2 运行（Weston 会话内）

```sh
export XDG_RUNTIME_DIR=/var/run
export WAYLAND_DISPLAY=wayland-0
# 仅当 libdecor 临时部署在示例目录时需要
export LD_LIBRARY_PATH=/root/kwik-gles/lib:$LD_LIBRARY_PATH
cd /root/kwik-gles && ./kwik-demo-linux-arm-gles
```

参数：`./kwik-demo-linux-arm-gles path/to/other.js` 可换 JS 入口。
退出后 Weston 桌面保持运行（与 DRM 路线不同，无需停 Weston）。

### 3.3 示例页面与交互

- 首页：运行状态卡（显示输出 / 图形后端 / EGL 运行时 / 窗口后端）、交互自检（点击 +1）、
  最底部「进入综合测试示例」跳转按钮；
- 综合测试页 `comprehensive.js`：三个页签（基础控件 / 表单选择 / 视觉样式）、
  按钮/输入框/复选框/开关/滑块/进度条/进度环/下拉/单选/多行文本/Spinner/柱状图，
  支持纵向滚动；顶部「返回」与底部「返回示例首页」均可回到首页，再次进入自动回到顶部；
- 输入：Weston seat 本机为 keyboard + touch（无 pointer），触摸走 `wl_touch` 单主触点；
  无系统 IME，文本输入需物理键盘或应用内键盘。

## 4. 验证与预期日志

```text
[demo] js = /root/kwik-gles/ui.js
[render] backend = OpenGL ES 3.0
[GL] EGL 1.5 vendor=ARM version=1.5 Bifrost-"g24p0-00eac0"
[GL] context ready: profile=GLES 3.0 vendor=ARM renderer=Mali-G52 version=OpenGL ES 3.2 ... glsl=OpenGL ES GLSL ES 3.20
PlatformWindowWayland: 创建成功 480x800（逻辑 480x800，scale 1.00，无边框）
[demo] runtime: layoutSize=480x800 renderScale=1.000
```

- 抓帧：`KWIK_CAPTURE=/tmp/kwik_gles.ppm ./kwik-demo-linux-arm-gles`
  从主 FBO 回读 480×800 PPM，可与 `weston-screenshooter` 截屏对比（本机 FBO 回读与
  Weston 截屏逐像素一致）；
- 玻璃路径自测：`./kwik-demo-linux-arm-gles /root/kwik-gles/glass.js`；
- 设备设备节点检查：`ls -l /dev/mali0`、`ls -l /usr/lib/libmali.so*`。

## 5. 屏幕适配与 Weston

- **逻辑/物理尺寸**：`wl_output.scale` / 分数缩放由平台后端处理；480×800@scale=1 时 1:1 显示，
  换 1024×600/1280×800 面板时 fullscreen 下由合成器下发逻辑尺寸，布局自动跟随；
- **全屏**：示例使用 `WindowOptions.fullscreen = true`，走 libdecor fullscreen，尺寸由
  xdg_toplevel configure 下发；desktop-shell 面板若占位，可在 `02-desktop.ini` 设
  `panel-position=none`；
- **480×800 面板适配**：Weston desktop-shell 默认按大屏配置，按
  [Weston Vulkan 开发指南 §1.7](Linux%20ARM%20Weston%20Vulkan%20开发指南.md) 调小
  `panel-scale` / launcher 尺寸（该适配同时适用于 GLES 路线）；
- **旋转/横屏**：由 Weston `[output] transform=` 决定，应用只跟随逻辑视口。

## 6. 常见问题

| 现象 | 原因 / 处理 |
|---|---|
| `libdecor-0.so.0: cannot open shared object file` | rootfs 未含 libdecor：Buildroot 启用 `BR2_PACKAGE_LIBDECOR=y` 重打镜像，或临时部署到 `/root/kwik-gles/lib` + `LD_LIBRARY_PATH` |
| `libwayland-client.so.0` / `libwayland-egl.so.1` 缺失 | sysroot/rootfs 的 Wayland 运行库不完整；确认 Weston 版本对应库在位 |
| `PlatformWindowWayland: 创建成功` 后无画面或退出 | 确认 `XDG_RUNTIME_DIR=/var/run`、`WAYLAND_DISPLAY=wayland-0` 且 Weston 运行中；检查 `/var/run/wayland-0` |
| EGL 初始化失败 / renderer 不是 Mali-G52 | 检查 `/dev/mali0`、`/usr/lib/libmali.so*` 与 `libEGL.so.1`/`libGLESv2.so.2` 是否指向 vendor libmali；查看 `EGL vendor` 日志 |
| `GLES 3.0 需要 GLES >= 3.0` | 运行时 driver 不是 GLES3 或误加载了错误 libEGL/libGLESv2 |
| 窗口有内容但中文不显示 | 缺少 `fonts/NotoSansSC-Regular.ttf`（资源按可执行文件同目录解析） |
| 返回首页卡片文字丢失/闪退 | 确认部署的是当前版本 `ui.js` + `comprehensive.js`（首页/综合页用常驻 Stack + visible 切换，非旧 StackIndex 零尺寸布局） |
| `weston-screenshooter` 报 `unauthorized` | stock Weston 仅授权 Super+S 客户端；调试镜像可按 Weston Vulkan 分册 §2.4 打开发补丁 |
| 点击 `进入综合测试示例` 无响应 | 确认 `comprehensive.js` 与 `ui.js` 同目录部署；查看日志 `[KwiK] Loading sub-module` |

## 7. 已知限制

- 无 Vulkan 后端；G3D `drawMesh` no-op、Video 流纹理不可用（GL 共享核心降级行为）；
- 无系统 IME；seat 无 pointer 时无 hover/鼠标光标（触摸 `wl_touch` 可用）；
- 仅支持 GLES 3.0+；不支持 ES2/ESSL100 降级（vendor 无 ES3 配置位时兼容回退仅作启动兜底）；
- EGLFS / fbdev 未接入；Mesa Panfrost GLES 路径未单独回归。
