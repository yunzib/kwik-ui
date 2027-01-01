# KwiK UI Linux ARM fbdev + GLES 3.0 开发指南

> 文档导航：[docs/README.md](../README.md) · [平台与后端支持矩阵](../平台与后端支持矩阵.md) · [Linux ARM 开发指南](Linux%20ARM%20开发指南.md)
>
> 适用组合：**fbdev 兼容输出 + GLES 3.0（GBM/EGL 离屏渲染 + CPU 拷入 `/dev/fb0`）**
> 参考设备：RK3566 泰山派（Buildroot 2024.02 / kernel 6.1.141 / vendor libmali g24p0 / DSI-1 480×800@60）
> 其他组合：[Weston Vulkan](Linux%20ARM%20Weston%20Vulkan%20开发指南.md) ·
> [Weston GLES](Linux%20ARM%20Weston%20GLES%20开发指南.md) ·
> [DRM Vulkan](Linux%20ARM%20DRM%20Vulkan%20开发指南.md) ·
> [DRM GLES](Linux%20ARM%20DRM%20GLES%20开发指南.md)

## 1. 适用场景与前置条件

用于需要兼容 `/dev/fb0` 输出的场景（遗留 fbdev 应用/工具链、仅验证 framebuffer 出图）。
当前 vendor libmali（wayland-gbm 构建）没有 fbdev EGL 平台，因此实现方式是：

1. GPU 仍经 `libgbm` + EGL window surface 离屏渲染（需要 `/dev/dri/card*`，但不接管 KMS master）；
2. `eglSwapBuffers` 后锁定 front BO，`gbm_bo_map` 映射 CPU，`PlatformWindowFBDev::PresentPixels`
   整帧拷贝到 `/dev/fb0` 的 mmap 映射（单缓冲直扫，无页翻转/垂直同步，可能有撕裂）；
3. 输入与 DRM 后端相同：evdev 触摸 + 键盘。

前置条件：

- 内核开启 `CONFIG_FB=y` + `CONFIG_DRM_FBDEV_EMULATION=y`，设备存在 `/dev/fb0`
  （`rockchipdrmfb`，480×800 / 32bpp / XRGB8888）；
- rootfs 有 vendor libmali 的 `libEGL.so.1`、`libGLESv2.so.2`、`libgbm.so.1`，且存在
  `/dev/dri/card0` 或 `/dev/dri/renderD128`（仅用于创建离屏 GBM/EGL 上下文）；
- root 权限打开 `/dev/fb0` 与 GPU 设备节点；运行前停止 Weston，不要同时跑 DRM 直出应用；
- 不需要 Vulkan/PanVK/loader/slangc，也不需要 `libdrm` 链接（`libgbm`/`libEGL` 运行时 dlopen）。

> 性能优先请使用 [DRM GLES](Linux%20ARM%20DRM%20GLES%20开发指南.md)：该路径 dma-buf 零拷贝
> 页翻转，无 CPU 拷贝；本路径受 `gbm_bo_map` 读取 + framebuffer 写入带宽限制（480×800 约
> 30fps 量级）。

### 1.1 内核开启 fbdev 兼容

SDK 内核默认未开 `CONFIG_FB`，设备上没有 `/dev/fb0`。在
`kernel/arch/arm64/configs/rk3566.config` 追加：

```config
CONFIG_FB=y
CONFIG_DRM_FBDEV_EMULATION=y
# CONFIG_FRAMEBUFFER_CONSOLE is not set
```

重新编译内核并刷入 boot 分区（`./build.sh kernel` → `output/firmware/boot.img`）。启动后确认：

```sh
cat /proc/fb                                  # 0 rockchipdrmfb
ls -l /dev/fb0
cat /sys/class/graphics/fb0/virtual_size      # 480,800
cat /sys/class/graphics/fb0/bits_per_pixel    # 32
fbset                                         # rgba 8/16,8/8,8/0,0/0（XRGB8888）
```

### 1.2 显示链路自检

```sh
/root/kwik-fbdev-gles/kwik-demo-linux-arm-fbdev-gles --fb-probe
```

不启动 GLES/UI，软件写 `/dev/fb0` 彩条 + 移动白块 6 秒；看到彩条 + 移动白块即
framebuffer 映射/尺寸/扫描输出正常。

## 2. 构建 SDK 与示例

### 2.1 构建 fbdev-GLES SDK（WSL，仓库根）

```sh
cmake --preset linux-aarch64-fbdev-gles
cmake --build build-aarch64-fbdev-gles -j"$(nproc)"
cmake --install build-aarch64-fbdev-gles    # → build-aarch64-fbdev-gles/install
```

预设等价于：

```text
KWIK_PLATFORM_BACKEND=fbdev
KWIK_RENDER_VULKAN=OFF
KWIK_RENDER_GLES=ON
KWIK_BUILD_STD=cxx17
```

工具链文件对 `fbdev` 后端不要求 `wayland-client`/`libdecor-0`、不要求 `libdrm.pc`，
GLES-only 构建不要求 Vulkan 头/slangc。首次构建后三方库产物在当前构建目录复用。

### 2.2 构建独立示例

```sh
cd examples/external-linux-arm-fbdev-gles
cmake -B build-aarch64-fbdev-gles -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake \
  -DKWIK_AARCH64_SDK="$HOME/rk3566/SDK"
cmake --build build-aarch64-fbdev-gles -j"$(nproc)"
```

产物：`build-aarch64-fbdev-gles/kwik-demo-linux-arm-fbdev-gles`（aarch64 ELF）。
示例显式设置 `cfg.backend = BackendType::OpenGLES`，资源按可执行文件所在目录解析，
并支持 `--fb-probe` 自检。详见
[`examples/external-linux-arm-fbdev-gles/README.md`](../../examples/external-linux-arm-fbdev-gles/README.md)。

## 3. 部署与运行

```sh
# 主机侧
scp examples/external-linux-arm-fbdev-gles/build-aarch64-fbdev-gles/kwik-demo-linux-arm-fbdev-gles root@<设备>:/root/kwik-fbdev-gles/
scp examples/external-linux-arm-fbdev-gles/ui.js examples/external-linux-arm-fbdev-gles/comprehensive.js root@<设备>:/root/kwik-fbdev-gles/
scp -r resources/fonts root@<设备>:/root/kwik-fbdev-gles/   # 只需 NotoSansSC-Regular.ttf
```

```sh
# 设备侧：先停 Weston（fbdev 与合成器不要同时占用显示）
/etc/init.d/S49weston stop
cd /root/kwik-fbdev-gles && ./kwik-demo-linux-arm-fbdev-gles

# 退出后恢复桌面
/etc/init.d/S49weston start
```

预期日志：

```text
PlatformWindowFBDev: /dev/fb0 480x800 bpp=32 stride=1920 rgba=8/16,8/8,8/0 id=rockchipdrmfb
PlatformWindowFBDev: 输入设备 /dev/input/event1（touch，X 0..480，Y 0..800）
[demo] backend = OpenGL ES 3.0（显式指定，fbdev-GBM 输出）
[render] backend = OpenGL ES 3.0
[GL] EGL 1.5 vendor=ARM version=1.5 Bifrost-"g24p0-00eac0"
[GL] context ready: profile=GLES 3.0 vendor=ARM renderer=Mali-G52 ...
[GL] FBDev present: bo stride=1920 map_stride=1920 480x800 -> /dev/fb0
```

抓帧：`KWIK_CAPTURE=/tmp/kwik.ppm ./kwik-demo-linux-arm-fbdev-gles` 从主 FBO 回读
480×800 PPM（拷入 fb0 前的渲染结果）。

## 4. 显示链路与实现要点

```text
UI 线程：PlatformWindowFBDev（/dev/fb0 mmap + evdev 输入）──► RenderThread（&window_）
渲染线程：GLBackend（KWIK_RENDER_FBDEV）
  ├─ 内部 FBO 渲染 UI（ESSL 300）
  ├─ present：blit → FBO 0（GBM surface ARGB8888 linear）
  ├─ eglSwapBuffers（swapInterval=0）
  ├─ gbm_surface_lock_front_buffer → gbm_bo_map
  └─ PlatformWindowFBDev::PresentPixels → 逐行拷入 /dev/fb0 映射 → unmap + release
```

- `PlatformWindowFBDev`（`packages/platform/window_fbdev.cppm` + `src/window_fbdev.cpp`）：
  `Create` 打开 `/dev/fb0`，`FBIOGET_VSCREENINFO/FSCREENINFO` 取 mode 并 mmap；`GetSize`
  返回 framebuffer 实际尺寸；`PresentPixels` 按 fb 的 RGBA 位偏移写入（XRGB8888 直接
  逐行 memcpy）；输入层与 `PlatformWindowDRM` 同款 evdev 翻译与 `BeginBlockingPoll`。
- `GLBackend`：`KWIK_RENDER_FBDEV` 分支（`packages/render/src/gl/gl_backend.cpp`）
  复用 DRM-GBM 的 GBM surface/EGL 初始化，本侧打开 `/dev/dri/card*`（不 `drmSetMaster`）
  创建 `gbm_device`；`present()` 经 `AsFbdevWindow()` 取窗口并调用 `PresentPixels`。
- `RenderThread`：`KWIK_RENDER_DRM || KWIK_RENDER_FBDEV` 构建把 `&window_` 作为
  `nativeHandle` 下发（`GetNativeHandle()` 返回 nullptr）。
- 构建约束：`KWIK_RENDER_GLES` 允许 `wayland` / `drm` / `fbdev`；`KWIK_RENDER_OPENGL`
  与 `KWIK_RENDER_GLES` 仍互斥。

## 5. 常见问题

| 现象 | 排查 |
|---|---|
| `PlatformWindowFBDev: 打不开 /dev/fb0` | 内核未开 `CONFIG_FB`/`CONFIG_DRM_FBDEV_EMULATION` 或未刷入新 boot.img |
| `/proc/fb` 为空 | 同上；确认 boot.img 是含新配置的内核 |
| 屏幕显示 Weston / 不是应用画面 | Weston 仍在运行，执行 `/etc/init.d/S49weston stop` |
| `[GL] fbdev: 打不开 /dev/dri/card*` | rootfs 缺少 GPU 设备节点或权限不足；fbdev-GLES 仍需要 DRM 节点做 GBM 离屏上下文 |
| `[GL] FBDev: PresentPixels 失败` | 应用渲染尺寸与 `/dev/fb0` 的 xres/yres 不一致（按 window.GetSize 配置宽高） |
| 画面撕裂 / 帧率约 30fps | fbdev 为单缓冲直扫 + CPU 整帧拷贝（约 24ms/帧），属预期；性能场景改用 DRM GLES |
| `/dev/fb0` 格式非 32bpp | 当前仅支持 32bpp RGBA8888 framebuffer，启动时会报错退出 |

## 6. 已知限制

- 单缓冲直扫：无页翻转/垂直同步，CPU 拷贝整帧（480×800 约 24ms），有撕裂，适合兼容性验证；
- 仍需 `/dev/dri` 与 `libgbm`/vendor libmali 创建离屏 GPU 上下文（纯只有 `/dev/fb0`、无 DRM/GPU
  驱动的设备无法使用 GPU 渲染路径；`LockBackBuffer` 恒 false，不提供软件模拟）；
- 全屏固定 framebuffer mode，无窗口管理/装饰/缩放，无系统 IME；
- 与 DRM GLES 相同的功能降级：G3D `drawMesh` no-op、Video 流纹理不可用。
