# KwiK UI · Linux ARM GLES 3.0 示例

RK3566 泰山派（Buildroot / Weston / Mali-G52 + vendor libmali）上的
Wayland 嵌入式 OpenGL ES 3.0 独立示例：480×800 竖屏、EGL/GLES（ESSL 300）
渲染、中文文本、State 绑定、触摸点击；不依赖 Vulkan/PanVK。

> Vulkan/PanVK 版 Wayland 示例见 [external-linux-arm](../external-linux-arm/)；
> DRM/KMS 裸屏示例见 [external-linux-arm-drm](../external-linux-arm-drm/)
> （DRM-GBM + GLES 版见 [external-linux-arm-drm-gles](../external-linux-arm-drm-gles/)）。

## 前置：构建 GLES 版框架 SDK（只编一次）

```bash
# 仓库根（WSL）
cmake --preset linux-aarch64-gles
cmake --build build-aarch64-gles -j"$(nproc)"
cmake --install build-aarch64-gles        # → build-aarch64-gles/install
```

预设底层等价：`KWIK_PLATFORM_BACKEND=wayland KWIK_RENDER_VULKAN=OFF
KWIK_RENDER_GLES=ON KWIK_BUILD_STD=cxx17`。

SDK 默认位置就是仓库根的 `build-aarch64-gles/install`，示例会自动找到；
其他位置用 `-DKWIK_SDK_PREFIX=<install前缀>` 或环境变量 `KWIK_SDK_PREFIX`。

## 交叉构建示例（只编 main.cpp）

```bash
cd examples/external-linux-arm-gles
cmake -B build-aarch64-gles -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
cmake --build build-aarch64-gles -j"$(nproc)"
```

SDK 路径（Buildroot sysroot）默认 `$HOME/rk3566/SDK`，其他路径用
`-DKWIK_AARCH64_SDK=<SDK根>` 或同名环境变量。
产物：`build-aarch64-gles/kwik-demo-linux-arm-gles`（aarch64 ELF）。

## 部署（设备 /root/kwik-gles）

```sh
# 主机侧
scp build-aarch64-gles/kwik-demo-linux-arm-gles root@<设备>:/root/kwik-gles/
scp ui.js comprehensive.js root@<设备>:/root/kwik-gles/
scp -r ../../resources/fonts root@<设备>:/root/kwik-gles/   # 只需其中的 NotoSansSC-Regular.ttf
```

若固件 rootfs 尚未包含 `libdecor-0`（原始基线 Buildroot 默认未启用），
可把 Buildroot 目标目录里的 `libdecor-0.so.0*` 暂放到设备
`/root/kwik-gles/lib/`，运行时设置 `LD_LIBRARY_PATH=/root/kwik-gles/lib`；
正式固件建议在 Buildroot 启用 `BR2_PACKAGE_LIBDECOR=y` 后重打 rootfs。

## 运行（Weston 会话）

```sh
export XDG_RUNTIME_DIR=/var/run
export WAYLAND_DISPLAY=wayland-0
export LD_LIBRARY_PATH=/root/kwik-gles/lib:$LD_LIBRARY_PATH   # 若 libdecor 临时部署在此
cd /root/kwik-gles && ./kwik-demo-linux-arm-gles
```

- 示例显式指定 `BackendType::OpenGLES`（不做自动探测/回退）；设备需运行
  kbase 内核（`/dev/mali0` 存在）并使用 vendor libmali 的 `libEGL/libGLESv2`。
- 无 Vulkan/PanVK 环境变量要求；GLES 版本基线为 3.0（ESSL 300）。
- 参数：`./kwik-demo-linux-arm-gles path/to/other.js` 可换入口。
- 首页底部「进入综合测试示例」按钮跳转到 `comprehensive.js` 综合测试页
  （控件/表单/视觉/进度环/柱状图分组演示，页内返回按钮回首页）。
- 抓帧：`KWIK_CAPTURE=/tmp/kwik.ppm ./kwik-demo-linux-arm-gles` 从主 FBO
  回读 PPM（480×800），可和 `weston-screenshooter` 截屏对比验证呈现。
- 日志预期：

```text
[render] backend = OpenGL ES 3.0
[GL] EGL 1.5 vendor=ARM version=1.5 Bifrost-"g24p0-00eac0"
[GL] context ready: profile=GLES 3.0 vendor=ARM renderer=Mali-G52 ...
PlatformWindowWayland: 创建成功 480x800
```

- 触摸：`wl_touch` 主触点已接通（点击/拖动可用）；seat 无 pointer，故无
  hover 态与鼠标光标；无系统 IME，文本输入需物理键盘/应用内键盘。
- 已知降级：G3D `drawMesh` no-op、Video 流纹理不可用（同桌面 GL 后端）。
