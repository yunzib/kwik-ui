# KwiK UI · Linux ARM fbdev + GLES 3.0 示例

RK3566 泰山派上的 **fbdev 兼容输出 + OpenGL ES 3.0** 独立示例：
GPU 经 GBM/EGL 离屏渲染（vendor libmali / Mali-G52），`eglSwapBuffers` 后
锁定 front buffer、映射 CPU，整帧拷入 `/dev/fb0`（单缓冲直扫，无页翻转）。
不经过 Vulkan/PanVK，也不接管 KMS master。

> DRM + GLES 零拷贝版见 [external-linux-arm-drm-gles](../external-linux-arm-drm-gles/)；
> Wayland + GLES 版见 [external-linux-arm-gles](../external-linux-arm-gles/)。

## 前置：内核开启 fbdev 兼容

SDK 内核默认 `CONFIG_FB` 未开，设备上没有 `/dev/fb0`。在
`kernel/arch/arm64/configs/rk3566.config` 追加：

```config
CONFIG_FB=y
CONFIG_DRM_FBDEV_EMULATION=y
# CONFIG_FRAMEBUFFER_CONSOLE is not set
```

重新编译并刷入 boot 分区（`./build.sh kernel` → `output/firmware/boot.img`）。
启动后确认：

```sh
cat /proc/fb                 # 0 rockchipdrmfb
cat /sys/class/graphics/fb0/virtual_size   # 480,800
cat /sys/class/graphics/fb0/bits_per_pixel # 32
fbset                        # 480x800-32，rgba 8/16,8/8,8/0,0/0（XRGB8888）
```

## 构建 fbdev-GLES 版框架 SDK（只编一次）

```bash
# 仓库根（WSL）
cmake --preset linux-aarch64-fbdev-gles
cmake --build build-aarch64-fbdev-gles -j"$(nproc)"
cmake --install build-aarch64-fbdev-gles    # → build-aarch64-fbdev-gles/install
```

预设底层等价：`KWIK_PLATFORM_BACKEND=fbdev KWIK_RENDER_VULKAN=OFF
KWIK_RENDER_GLES=ON KWIK_BUILD_STD=cxx17`。不需要 mesa/Vulkan/libdecor。

## 交叉构建示例（只编 main.cpp）

```bash
cd examples/external-linux-arm-fbdev-gles
cmake -B build-aarch64-fbdev-gles -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
cmake --build build-aarch64-fbdev-gles -j"$(nproc)"
```

SDK 路径默认 `$HOME/rk3566/SDK`（`-DKWIK_AARCH64_SDK` 覆盖）；产物：
`build-aarch64-fbdev-gles/kwik-demo-linux-arm-fbdev-gles`（aarch64 ELF）。

## 部署与运行

```sh
# 主机侧
scp build-aarch64-fbdev-gles/kwik-demo-linux-arm-fbdev-gles root@<设备>:/root/kwik-fbdev-gles/
scp ui.js comprehensive.js root@<设备>:/root/kwik-fbdev-gles/
scp -r ../../resources/fonts root@<设备>:/root/kwik-fbdev-gles/   # 只需 NotoSansSC-Regular.ttf
```

```sh
# 设备侧：先停 Weston（fbdev 与合成器不要同时占用显示）
/etc/init.d/S49weston stop
cd /root/kwik-fbdev-gles && ./kwik-demo-linux-arm-fbdev-gles
```

运行前提：

1. 内核已开启 `CONFIG_FB` + `CONFIG_DRM_FBDEV_EMULATION`，存在 `/dev/fb0`
   （480×800 / 32bpp / XRGB8888）。
2. rootfs 有 vendor libmali 的 `libEGL.so.1`、`libGLESv2.so.2`、
   `libgbm.so.1`，且 `/dev/dri/card0` 存在（仅用于创建离屏 GBM/EGL 上下文，
   不接管 KMS）。root 权限打开 `/dev/fb0` 与 `/dev/dri/card0`。
3. Weston 必须停止；运行时不要同时跑 DRM 直出应用。
4. 无 Vulkan/PanVK 环境变量要求；GLES 基线为 3.0（ESSL 300）。
5. 退出示例后恢复桌面：`/etc/init.d/S49weston start`。

### 显示链路自检

```sh
/root/kwik-fbdev-gles/kwik-demo-linux-arm-fbdev-gles --fb-probe
```

不启动 GLES/UI，软件写 `/dev/fb0` 彩条 + 移动白块 6 秒：看到彩条 + 移动
白块即 framebuffer 映射/尺寸/扫描输出正常。

### 预期日志

```text
[demo] backend = OpenGL ES 3.0（显式指定，fbdev-GBM 输出）
PlatformWindowFBDev: /dev/fb0 480x800 bpp=32 stride=1920 rgba=8/16,8/8,8/0 id=rockchipdrmfb
[render] backend = OpenGL ES 3.0
[GL] EGL 1.5 vendor=ARM version=1.5 Bifrost-"g24p0-00eac0"
[GL] context ready: profile=GLES 3.0 vendor=ARM renderer=Mali-G52 ...
[GL] FBDev present: bo stride=1920 map_stride=1920 480x800 -> /dev/fb0
```

抓帧：`KWIK_CAPTURE=/tmp/kwik.ppm ./kwik-demo-linux-arm-fbdev-gles` 从主 FBO
回读 480×800 PPM（在拷入 fb0 前的渲染结果）。

- 参数：`./kwik-demo-linux-arm-fbdev-gles path/to/other.js` 可换入口。
- 首页底部「进入综合测试示例」按钮跳转到 `comprehensive.js` 综合测试页
  （控件/表单/视觉/进度环/柱状图分组演示，页内返回按钮回首页）。
- 输入：evdev 触摸（单主触点）+ 键盘，按下抬起触发 `onClick`。
- 已知限制：fbdev 是单缓冲直扫（无页翻转/垂直同步），整帧 CPU 拷贝到
  framebuffer 约 24ms（480×800），界面刷新约 30fps 量级且可能有撕裂；
  高性能场景请使用 DRM-GLES 零拷贝路径。全屏固定 mode，无窗口管理/装饰/
  缩放，无系统 IME；G3D `drawMesh` no-op、Video 流纹理不可用。
