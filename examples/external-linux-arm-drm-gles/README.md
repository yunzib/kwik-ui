# KwiK UI · Linux ARM DRM 裸屏 GLES 3.0 示例

RK3566 泰山派上的 **DRM/KMS 直出 + OpenGL ES 3.0** 独立示例（无 Weston）：
EGL/GBM 离屏渲染，dma-buf 零拷贝交 `PlatformWindowDRM::PresentDmabuf` 完成页翻转，
不依赖 Vulkan/PanVK，使用 BSP vendor libmali（Mali-G52）。

> DRM + Vulkan/PanVK 版见 [external-linux-arm-drm](../external-linux-arm-drm/)；
> Wayland + GLES 版见 [external-linux-arm-gles](../external-linux-arm-gles/)。

## 前置：构建 DRM-GLES 版框架 SDK（只编一次）

```bash
# 仓库根（WSL）
cmake --preset linux-aarch64-drm-gles
cmake --build build-aarch64-drm-gles -j"$(nproc)"
cmake --install build-aarch64-drm-gles    # → build-aarch64-drm-gles/install
```

预设底层等价：`KWIK_PLATFORM_BACKEND=drm KWIK_RENDER_VULKAN=OFF
KWIK_RENDER_GLES=ON KWIK_BUILD_STD=cxx17`。不需要 mesa/Vulkan/libdecor。

## 交叉构建示例（只编 main.cpp）

```bash
cd examples/external-linux-arm-drm-gles
cmake -B build-aarch64-drm-gles -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
cmake --build build-aarch64-drm-gles -j"$(nproc)"
```

SDK 路径默认 `$HOME/rk3566/SDK`（`-DKWIK_AARCH64_SDK` 覆盖）；产物：
`build-aarch64-drm-gles/kwik-demo-linux-arm-drm-gles`（aarch64 ELF）。

## 部署与运行

```sh
# 主机侧
scp build-aarch64-drm-gles/kwik-demo-linux-arm-drm-gles root@<设备>:/root/kwik-drm-gles/
scp ui.js comprehensive.js root@<设备>:/root/kwik-drm-gles/
scp -r ../../resources/fonts root@<设备>:/root/kwik-drm-gles/   # 只需 NotoSansSC-Regular.ttf
```

```sh
# 设备侧：先停 Weston 释放 DRM master
/etc/init.d/S49weston stop
cd /root/kwik-drm-gles && ./kwik-demo-linux-arm-drm-gles
```

运行前提：

1. kbase 内核与 vendor libmali：`/dev/mali0` 存在，rootfs 有 `libEGL.so.1`、
   `libGLESv2.so.2`、`libgbm.so.1`（Buildroot `rockchip-mali` 基线已带）。
2. root 或 `video` 组权限打开 `/dev/dri/card0`；Weston 必须停止。
3. 无 Vulkan/PanVK 环境变量要求；GLES 基线为 3.0（ESSL 300）。
4. 退出示例后恢复桌面：`/etc/init.d/S49weston start`。

### 显示链路自检

```sh
/root/kwik-drm-gles/kwik-demo-linux-arm-drm-gles --kms-probe
```

不启动 GLES/UI，软件画彩条并翻页 6 秒：看到彩条 + 移动白块即 KMS
master/mode/页翻转正常；进程退出后 CRTC 恢复，Weston 可重新启动。

### 预期日志

```text
[demo] backend = OpenGL ES 3.0（显式指定，DRM-GBM）
[render] backend = OpenGL ES 3.0
[GL] EGL 1.5 vendor=ARM version=1.5 Bifrost-"g24p0-00eac0"
[GL] context ready: profile=GLES 3.0 vendor=ARM renderer=Mali-G52 ...
[GL] DRM-GBM present: bo fd=... stride=... offset=0 modifier=0x0
```

抓帧：`KWIK_CAPTURE=/tmp/kwik.ppm ./kwik-demo-linux-arm-drm-gles` 从主 FBO
回读 480×800 PPM（在 dma-buf 上屏前的渲染结果）。

- 参数：`./kwik-demo-linux-arm-drm-gles path/to/other.js` 可换入口。
- 首页底部「进入综合测试示例」按钮跳转到 `comprehensive.js` 综合测试页
  （控件/表单/视觉/进度环/柱状图分组演示，页内返回按钮回首页）。
- 输入：evdev 触摸（单主触点）+ 键盘，按下抬起触发 `onClick`。
- 已知限制：全屏固定 KMS mode，无窗口管理/装饰/缩放；无系统 IME；
  G3D `drawMesh` no-op、Video 流纹理不可用。
